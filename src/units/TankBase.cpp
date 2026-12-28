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

#include <units/TankBase.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <House.h>
#include <Game.h>
#include <Map.h>
#include <Explosion.h>
#include <ScreenBorder.h>
#include <SoundPlayer.h>
#include <mod/ModManager.h>

#include <structures/StructureBase.h>
#include <players/QuantBotMissionAuthority.h>

#define RANDOMTURRETTURNTIMER 8000    //less of this makes tank turrets randomly turn more

void TankBase::blitCarried(FixPoint x, FixPoint y, int angle) {
    // The turret points forward while the tank hangs under a carryall.
    const auto ownTurretAngle = drawnTurretAngle;
    drawnTurretAngle = angle;
    TrackedUnit::blitCarried(x, y, angle);
    drawnTurretAngle = ownTurretAngle;
}

TankBase::TankBase(House* newOwner) : TrackedUnit(newOwner) {
    TankBase::init();

    drawnTurretAngle = currentGame->randomGen.rand(0, 7);
    turretAngle = drawnTurretAngle;
}

TankBase::TankBase(House* newOwner, bool turretTurns) : TrackedUnit(newOwner) {
    turreted = turretTurns;
}

TankBase::TankBase(InputStream& stream, bool turretTurns, bool turretSaved) : TrackedUnit(stream) {
    turreted = turretTurns;
    if(turretSaved) {
        turretAngle = stream.readFixPoint();
        drawnTurretAngle = stream.readSint8();
        closeTarget.load(stream);
    } else {
        turretAngle = drawnTurretAngle = drawnAngle;
    }
}

TankBase::TankBase(InputStream& stream) : TrackedUnit(stream) {
    TankBase::init();

    turretAngle = stream.readFixPoint();
    drawnTurretAngle = stream.readSint8();

    closeTarget.load(stream);
}

void TankBase::init() {
    turreted = true;
}

TankBase::~TankBase() = default;

void TankBase::save(OutputStream& stream) const {
    TrackedUnit::save(stream);
    if(!turreted) return;

    stream.writeFixPoint(turretAngle);
    stream.writeSint8(drawnTurretAngle);

    closeTarget.save(stream);
}

void TankBase::setTurretAngle(int newAngle) {
    if((newAngle >= 0) && (newAngle < NUM_ANGLES)) {
        turretAngle = drawnTurretAngle = newAngle;
    }
}

int TankBase::getCurrentAttackAngle() const {
    return turreted ? drawnTurretAngle : TrackedUnit::getCurrentAttackAngle();
}

void TankBase::refreshGraphics() {
    TrackedUnit::refreshGraphics();
    if(owner != nullptr && gunGraphicID >= 0 && pGFXManager != nullptr) {
        turretGraphic = pGFXManager->getObjPic(gunGraphicID, owner->getHouseID());
    }
}

void TankBase::blitRazorTank() {
    const int x = screenborder->world2screenX(realX);
    const int y = screenborder->world2screenY(realY);
    SDL_Texture* hull = graphic[currentZoomlevel];
    SDL_Texture* turret = turretGraphic[currentZoomlevel];
    // The turret sheet's second row is the recoil after a shell has left the gun. The hack shows it until it
    // next turns the tank, two to four of its frames; its mini-rockets have none.
    const bool recoil = lastFiredBulletType != Bullet_SmallRocket && lastFiredBulletType != Bullet_Rocket
        && currentGame->getGameTime() - enhancedCombatAnimationStartMs < 4*GAMESPEED_DEFAULT;
    const SDL_Rect hullSource = calcSpriteSourceRect(hull, drawnAngle, numImagesX);
    const SDL_Rect hullDest = calcSpriteDrawingRect(hull, x, y, numImagesX, 1, HAlign::Center, VAlign::Center);
    SDL_RenderCopy(renderer, hull, &hullSource, &hullDest);
    const SDL_Rect turretSource = calcSpriteSourceRect(turret, turreted ? drawnTurretAngle : drawnAngle, NUM_ANGLES, recoil ? 1 : 0, 2);
    const SDL_Rect turretDest = calcSpriteDrawingRect(turret, x, y, NUM_ANGLES, 2, HAlign::Center, VAlign::Center);
    SDL_RenderCopy(renderer, turret, &turretSource, &turretDest);

    if(isBadlyDamaged()) {
        drawSmoke(x, y);
    }
}

void TankBase::navigate() {
    if(turreted && moving && !justStoppedMoving) {
        if(location == destination) {
            targetAngle = INVALID;
        } else {
            // change the turret angle so it faces the direction we are moving in
            targetAngle = destinationDrawnAngle(location, destination);
        }
    }
    TrackedUnit::navigate();
}

void TankBase::idleAction() {
    if(!turreted) {
        TrackedUnit::idleAction();
        return;
    }
    if(!canIdleFidget()) return;
    // Deterministic turret sweep & occasional track pivot across GUARD, AREAGUARD, and AMBUSH.
    const Uint32 h = idleFidgetHash(getObjectID(), currentGame->getGameCycleCount() / 128u);
    const Uint32 roll = h % 100u;
    if(roll < 38u) {
        // Turret scans left/right by 1..2 octants (occasionally 3 for a wider look).
        static constexpr int kScanSteps[8] = { -2, -1, -1, 1, 1, 2, -3, 3 };
        const int delta = kScanSteps[(h >> 8) & 7u];
        targetAngle = static_cast<Sint8>((drawnTurretAngle + delta + NUM_ANGLES) % NUM_ANGLES);
    } else if(roll < 54u) {
        // Tracks/hull gently pivot by one octant (45 deg) to re-angle on guard.
        const int delta = ((h >> 8) & 1u) ? 1 : -1;
        nextSpotAngle = static_cast<Sint8>((drawnAngle + delta + NUM_ANGLES) % NUM_ANGLES);
    }
}

void TankBase::revalidateMissionTarget() {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    TrackedUnit::revalidateMissionTarget();
    if(!turreted) return;
    const Uint32 rawID = closeTarget.getObjectID();
    if(rawID == NONE_ID) return;
    if(!missionTargetSearchScoped()) return;
    const ObjectBase* candidate = currentGame->getObjectManager().getObject(rawID);
    if(candidate == nullptr || !allowsMissionTarget(*candidate)) {
        closeTarget.pointTo(NONE_ID);
        targetAngle = INVALID;
    }
}

void TankBase::engageTarget() {
    if(!turreted) {
        TrackedUnit::engageTarget();
        return;
    }
    revalidateMissionTarget();

    TrackedUnit::engageTarget();


    if(closeTarget && (closeTarget.getObjPointer() == nullptr)) {
        // the target does not exist anymore
        // => release target
        closeTarget.pointTo(NONE_ID);
        return;
    }

    if(closeTarget && !closeTarget.getObjPointer()->isActive()) {
        // the target changed its state to inactive
        // => release target
        closeTarget.pointTo(NONE_ID);
        return;
    }

    if(closeTarget && !canAttack(closeTarget.getObjPointer())) {
        // the target cannot be attacked anymore
        // => release target
        closeTarget.pointTo(NONE_ID);
        return;
    }

    if(target && (targetDistance <= getWeaponRangeAgainst(target.getObjPointer())) && !targetFriendly) {
        // we already have a (non-friendly) target in weapon range
        // => we need no close temporary target
        closeTarget.pointTo(NONE_ID);
        return;
    }

    if(closeTarget) {
        Coord targetLocation = closeTarget.getObjPointer()->getClosestPoint(location);
        FixPoint closeTargetDistance = getWeaponDistanceTo(*closeTarget.getObjPointer());

        if(closeTargetDistance > getWeaponRangeAgainst(closeTarget.getObjPointer())) {
            // we are too far away
            closeTarget.pointTo(NONE_ID);
            return;
        }

        targetAngle = destinationDrawnAngle(location, targetLocation);

        if(drawnTurretAngle == targetAngle) {
            ObjectPointer temp = target;
            target = closeTarget;
            attack();
            target = temp;
        }
    }
}

void TankBase::targeting() {
    if(!turreted) {
        TrackedUnit::targeting();
        return;
    }
    revalidateMissionTarget();
    if(findTargetTimer == 0) {
        if(attackMode != STOP && !closeTarget && ((!moving && !justStoppedMoving) || drivesWithoutPause())) {
            // find a temporary target
            closeTarget = findTarget();
        }
    }

    TrackedUnit::targeting();
}

void TankBase::turn() {
    if(!turreted) {
        TrackedUnit::turn();
        return;
    }
    FixPoint angleLeft = 0;
    FixPoint angleRight = 0;

    if(!moving && (usesDynastyGroundTiming() || !justStoppedMoving)) {
        if(nextSpotAngle != INVALID && !turnDynastyBody(nextSpotAngle)) {
            if(angle > nextSpotAngle) {
                angleRight = angle - nextSpotAngle;
                angleLeft = FixPoint::abs(8-angle) + nextSpotAngle;
            } else if (angle < nextSpotAngle) {
                angleRight = FixPoint::abs(8-nextSpotAngle) + angle;
                angleLeft = nextSpotAngle - angle;
            }

            const FixPoint speed=currentGame->objectData.data[itemID][getProductionHouseID()].turnspeed;
            if(usesDynastyGroundTiming() && std::min(angleLeft,angleRight)<=speed) {
                angle=nextSpotAngle; drawnAngle=nextSpotAngle;
            } else if(angleLeft <= angleRight) {
                turnLeft();
            } else {
                turnRight();
            }
        }
    }

    if(targetAngle != INVALID) {
        if(turretAngle > targetAngle) {
            angleRight = turretAngle - targetAngle;
            angleLeft = FixPoint::abs(8-turretAngle) + targetAngle;
        } else if (turretAngle < targetAngle) {
            angleRight = FixPoint::abs(8-targetAngle) + turretAngle;
            angleLeft = targetAngle - turretAngle;
        }

        if(angleLeft <= angleRight) {
            turnTurretLeft();
        } else {
            turnTurretRight();
        }
    }
}

FixPoint TankBase::turretTurnStep() const {
    const FixPoint bodyTurnSpeed = currentGame->objectData.data[itemID][getProductionHouseID()].turnspeed;
    // The hack turns hull and turret alike every second frame, and the hull also with every movement tick.
    if(ModManager::instance().isMegaDriveContentActive()) return bodyTurnSpeed*0.6_fix;
    return itemID==Unit_Tank || itemID==Unit_SiegeTank ? bodyTurnSpeed : turretTurnSpeed;
}

void TankBase::turnTurretLeft() {
    turretAngle += turretTurnStep();
    if(turretAngle >= 7.5_fix) {
        drawnTurretAngle = lround(turretAngle) - NUM_ANGLES;
        turretAngle -= NUM_ANGLES;
    } else {
        drawnTurretAngle = lround(turretAngle);
    }
}

void TankBase::turnTurretRight() {
    turretAngle -= turretTurnStep();
    if(turretAngle <= -0.5_fix) {
        drawnTurretAngle = lround(turretAngle) + NUM_ANGLES;
        turretAngle += NUM_ANGLES;
    } else {
        drawnTurretAngle = lround(turretAngle);
    }
}
