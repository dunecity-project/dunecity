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

#include <Bullet.h>
#include <DynastyProjectile.h>
#include <InfantryBalance.h>
#include <units/UnitBase.h>
#include <units/Trooper.h>
#include <units/AmbientAirplane.h>
#include <sand.h>
#include <dunecity/CityAircraftPolicy.h>
#include <Achievements/AchievementEvents.h>
#include <misc/RazorMissionRules.h>
#include <mod/ModManager.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <misc/HighResTextureScale.h>
#include <misc/MegaDriveGraphics.h>
#include <cmath>
#include <SoundPlayer.h>
#include <ObjectBase.h>
#include <Game.h>
#include <Map.h>
#include <House.h>
#include <Explosion.h>

#include <misc/draw_util.h>
#include <misc/exceptions.h>

#include <algorithm>


namespace {
DynastyProjectile::Parameters flight(int bulletID) {
    if(currentGame->usesRazorUnitRules()) {
        const MegaDriveRules& rules = currentGame->megaDriveRules();
        switch(bulletID) {
            case Bullet_Rocket:         return rules.rocket;
            case Bullet_DRocket:        return rules.gasRocket;
            case Bullet_TurretRocket:   return rules.turretRocket;
            case Bullet_SmallRocket:    return rules.smallRocket;
            case Bullet_LargeRocket:    return rules.deathHand;
            default: break;
        }
    }
    return DynastyProjectile::parameters(bulletID);
}
}

Bullet::Bullet(Uint32 shooterID, Coord* newRealLocation, Coord* newRealDestination, Uint32 bulletID, int damage, bool air, const ObjectBase* pTarget)
{
    airAttack = air;

    this->shooterID = shooterID;

    this->owner = currentGame->getObjectManager().getObject(shooterID)->getOwner();

    this->bulletID = bulletID;

    this->damage = damage;

    target.pointTo(pTarget);

    Bullet::init();

    const ObjectBase* pShooter = currentGame->getObjectManager().getObject(shooterID);
    // Attribution is fixed here, at firing time, not at impact.
    provenance = DeviationReward::liveProvenance(pShooter, owner);
    if(bulletID == Bullet_DRocket) {
        auto& authority = currentGame->getQuantBotMissionAuthority();
        captureOrigin = authority.firedOrigin(*currentGame, *pShooter);
        captureOriginID = authority.fired(*this);
    }
    const bool usesPreciseFlameTrajectory = bulletID == Bullet_Flame
        && pShooter != nullptr
        && (pShooter->getItemID() == Unit_Trooper
            || pShooter->getItemID() == Structure_Flamepost
            || (ModManager::instance().isTornieFamilyContentActive()
                && (pShooter->getItemID() == Unit_FlameTrooper || pShooter->getItemID() == Unit_FlameQuad)));
    if(usesPreciseFlameTrajectory) {
        // Trooper rockets travel directly to their target. Keep the flame
        // projectile and impact, but remove the delayed point-blank miss.
        detonationTimer = 0;
    }

    if(flight(bulletID).step) {
        if(pTarget && pTarget->isAFlyingUnit()) detonationTimer *= 2;
    } else if(bulletID == Bullet_Flame && detonationTimer > 0
              && pTarget && pTarget->isAFlyingUnit()) {
        detonationTimer = 50;
    }

    destination = *newRealDestination;

    if(razorWave()) {
        // Starts half a tile in front of the tank, at the target's middle; see updateRazorWave().
        detonationTimer = kRazorWaveSteps;
    } else if(bulletID == Bullet_Sonic || bulletID == Bullet_SonicTrike) {
        int diffX = destination.x - newRealLocation->x;
        int diffY = destination.y - newRealLocation->y;

        const int sourceUnit = (bulletID == Bullet_SonicTrike) ? Unit_SonicTrike : Unit_SonicTank;
        int weaponrange = ModManager::instance().isTornieFamilyContentActive() && pShooter
            ? pShooter->getWeaponRange() : currentGame->objectData.data[sourceUnit][owner->getHouseID()].weaponrange;

        if((diffX == 0) && (diffY == 0)) {
            diffY = weaponrange*TILESIZE;
        }

        FixPoint square_root = FixPoint::sqrt(diffX*diffX + diffY*diffY);
        FixPoint ratio = (weaponrange*TILESIZE)/square_root;
        destination.x = newRealLocation->x + floor(diffX*ratio);
        destination.y = newRealLocation->y + floor(diffY*ratio);
    } else if((bulletID == Bullet_Rocket || bulletID == Bullet_DRocket) && (!currentGame->usesRazorUnitRules() || currentGame->megaDriveRules().rocketsStray)) {
        // (Razor's and Full Version's rockets are aimed at the target's middle and never stray.)
        const int tiles = DynastyProjectile::distance(*newRealLocation, *newRealDestination) / TILESIZE;
        const int limit = currentGame->randomGen.rand(0, 15) != 0
            ? tiles + 8 : currentGame->randomGen.rand(0, 255) + 8;
        int radius = currentGame->randomGen.rand(0, 255);
        while(radius > limit) radius /= 2;
        const int direction = currentGame->randomGen.rand(0, 255);
        const Coord scattered = destination + Coord(
            (DynastyProjectile::k_stepX[direction] * radius / 128) * 4,
            -(DynastyProjectile::k_stepY[direction] * radius / 128) * 4);
        // Dynasty rejects scatter outside its map instead of wrapping it.
        if(scattered.x >= 0 && scattered.y >= 0
           && scattered.x < currentGameMap->getSizeX()*TILESIZE
           && scattered.y < currentGameMap->getSizeY()*TILESIZE) destination = scattered;
    } else if(bulletID == Bullet_Flame && !usesPreciseFlameTrajectory) {
        // Mod-only flames retain their previous scatter and flight rules.
        const int tiles = std::max(0, lround(distanceFrom(*newRealLocation, *newRealDestination)/TILESIZE));
        const int limit = currentGame->randomGen.rand(0, 15) != 0 ? tiles+8 : currentGame->randomGen.rand(0, 255)+8;
        int radius = currentGame->randomGen.rand(0, 255);
        while(radius > limit) radius /= 2;
        const auto theta = 2 * FixPt_PI * currentGame->randomGen.randFixPoint();
        destination.x += lround(FixPoint::cos(theta)*radius);
        destination.y -= lround(FixPoint::sin(theta)*radius);
    }

    realX = newRealLocation->x;
    realY = newRealLocation->y;
    source.x = newRealLocation->x;
    source.y = newRealLocation->y;
    location.x = newRealLocation->x/TILESIZE;
    location.y = newRealLocation->y/TILESIZE;

    // v0.96.4: Launch toward original target, rockets steer toward scattered destination during flight
    FixPoint angleRad =  destinationAngleRad(*newRealLocation, *newRealDestination);
    angle = RadToDeg256(angleRad);
    drawnAngle = lround(numFrames*angle/256) % numFrames;

    xSpeed = speed * FixPoint::cos(angleRad);
    ySpeed = speed * -FixPoint::sin(angleRad);
    if(flight(bulletID).step) {
        projectileHeading = DynastyProjectile::direction(*newRealLocation * 4, *newRealDestination * 4) & 255;
        projectileAim = projectileHeading;
        projectileTargetPosition = pTarget ? pTarget->getCenterPoint()*4 : *newRealDestination*4;
        projectileClock = (currentGame->getGameCycleCount()*48ULL) % 600;
        angle = (64-projectileHeading+256)&255;
        drawnAngle = lround(numFrames*angle/256) % numFrames;
    }
    if(razorWave()) {
        projectileHeading = DynastyProjectile::direction(*newRealLocation * 4, *newRealDestination * 4) & 255;
        projectileClock = (currentGame->getGameCycleCount()*48ULL) % 600;
        const Coord start = DynastyProjectile::move(*newRealLocation * 4, projectileHeading, 128);
        realX = FixPoint(start.x)/4;
        realY = FixPoint(start.y)/4;
        xSpeed = ySpeed = 0;
    }
}

Bullet::Bullet(InputStream& stream)
{
    bulletID = stream.readUint32();

    airAttack = stream.readBool();
    target.load(stream);
    damage = stream.readSint32();

    shooterID = stream.readUint32();
    Uint32 x = stream.readUint32();
    if(x < NUM_HOUSES) {
        owner = currentGame->getHouse(x);
    } else {
        owner = currentGame->getHouse(0);
    }

    source.x = stream.readSint32();
    source.y = stream.readSint32();
    destination.x = stream.readSint32();
    destination.y = stream.readSint32();
    location.x = stream.readSint32();
    location.y = stream.readSint32();
    realX = stream.readFixPoint();
    realY = stream.readFixPoint();

    xSpeed = stream.readFixPoint();
    ySpeed = stream.readFixPoint();

    drawnAngle = stream.readSint8();
    angle = stream.readFixPoint();

    Bullet::init();

    // A shot already in the air keeps the credit it was fired with. Pre-9849 saves have no
    // record of it, so those shots cannot earn an attributed outgoing reward.
    if(currentGame->getLoadedSavegameVersion() >= 9849) {
        provenance.load(stream);
    } else {
        provenance.beneficiaryHouse = DeviationReward::Provenance::LegacyUnknownBeneficiary;
    }

    if(currentGame->getLoadedSavegameVersion() >= 9845) {
        detonationTimer = stream.readSint16();
        projectileClock = stream.readUint16();
        projectileHeading = stream.readUint8();
        projectileAim = stream.readUint8();
        projectileTurn = stream.readSint8();
        projectileDistance = stream.readSint32();
        projectileTargetPosition.x = stream.readSint32();
        projectileTargetPosition.y = stream.readSint32();
        if(projectileClock >= 600 || projectileDistance < 0) THROW(std::runtime_error, "Invalid projectile state");
    } else {
        detonationTimer = stream.readSint8();
        if(flight(bulletID).step) {
            // Old saves count 16ms cycles, new missiles count 50ms movement updates.
            detonationTimer = std::max(0, (detonationTimer*16+49)/50);
            projectileHeading = (64-lround(angle)+256)&255;
            projectileAim = projectileHeading;
            const auto* object = target.getObjPointer();
            projectileTargetPosition = object ? object->getCenterPoint()*4 : destination*4;
            projectileClock = (currentGame->getGameCycleCount()*48ULL) % 600;
        }
    }
}

void Bullet::init()
{
    explodesAtGroundObjects = false;

    int houseID = owner->getHouseID();

    switch(bulletID) {
        case Bullet_DRocket: {
            numFrames = 16;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_MediumRocket, houseID);
        } break;

        case Bullet_Slow:
        case Bullet_Heal: {
            damageRadius = 0;
            speed = 19.2_fix;
            detonationTimer = -1;
            numFrames = 16;
            graphic = pGFXManager->getObjPic(bulletID == Bullet_Slow ? ObjPic_SlowRocket : ObjPic_Bullet_MediumRocket, houseID);
        } break;
        case Bullet_Napalm: {
            damageRadius = TILESIZE;
            speed = 32.0_fix;
            detonationTimer = -1;
            numFrames = 16;
            graphic = pGFXManager->getObjPic(ObjPic_NapalmRocket, houseID);
        } break;
case Bullet_LargeRocket: {
            numFrames = 16;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_LargeRocket, houseID);
        } break;

        case Bullet_Rocket: {
            numFrames = 16;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_MediumRocket, houseID);
        } break;

        case Bullet_TurretRocket: {
            numFrames = 16;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_MediumRocket, houseID);
        } break;

        case Bullet_ShellSmall: {
            damageRadius = TILESIZE/2;
            explodesAtGroundObjects = true;
            speed = 20;
            detonationTimer = -1;
            numFrames = 1;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_Small, houseID);
        } break;

        case Bullet_ShellMedium: {
            damageRadius = TILESIZE/2;
            explodesAtGroundObjects = true;
            speed = 20;
            detonationTimer = -1;
            numFrames = 1;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_Medium, houseID);
        } break;

        case Bullet_ShellLarge: {
            damageRadius = TILESIZE/2;
            explodesAtGroundObjects = true;
            speed = 20;
            detonationTimer = -1;
            numFrames = 1;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_Large, houseID);
        } break;

        case Bullet_ShellTurret: {
            damageRadius = TILESIZE/2;
            explodesAtGroundObjects = true;
            speed = 20;
            detonationTimer = -1;
            numFrames = 1;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_Medium, houseID);
        } break;

        case Bullet_Bomb: {
            // The city airplane's bomb (AmbientAirplane::dropBomb, dropStick), dropping back from
            // the plane for CityAircraft::kBombFallCycles and only going off where it was aimed.
            // The stick's heavy bomb is the Death Hand's rocket picture, pointing along the
            // plane's course; the aimed rule keeps the large shell.
            damageRadius = TILESIZE/2;
            explodesAtGroundObjects = false;
            speed = DuneCity::CityAircraft::bombSpeed();
            detonationTimer = -1;
            if(currentGame->getGameInitSettings().getGameOptions().cityPlaneCarpetBombing) {
                // The heavy bomb's blast against ground units: a tile and a half (Map::damage).
                damageRadius = DuneCity::CityAircraft::kStickUnitBlastTiles2 * TILESIZE / 2;
                numFrames = 16;
                graphic = pGFXManager->getObjPic(ObjPic_Bullet_LargeRocket, houseID);
            } else {
                numFrames = 1;
                graphic = pGFXManager->getObjPic(ObjPic_Bullet_Large, houseID);
            }
        } break;

        case Bullet_SmallRocket: {
            numFrames = 16;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_SmallRocket, houseID);
        } break;

        case Bullet_Sonic:
        case Bullet_SonicTrike: {
            damageRadius = (TILESIZE*3)/4;
            speed = 6;  // For Sonic bullets this is only half the actual speed; see Bullet::update()
            numFrames = 1;
            detonationTimer = (bulletID == Bullet_SonicTrike) ? 28 : 45;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_Sonic, HOUSE_HARKONNEN);    // no color remapping
        } break;

        case Bullet_Sandworm: {
            THROW(std::domain_error, "Cannot init 'Bullet_Sandworm': Not allowed!");
        } break;

        case Bullet_Flame: {
            damageRadius = TILESIZE;
            speed = 19.2_fix;
            numFrames = 16;
            detonationTimer = 22;
            graphic = pGFXManager->getObjPic(ObjPic_Bullet_MediumRocket, HOUSE_HARKONNEN);
        } break;

        default: {
            THROW(std::domain_error, "Unknown Bullet type %d!", bulletID);
        } break;
    }
    // The hack's shells take a quarter of a tile in one frame of 60 a second.
    if(speed == 20 && explodesAtGroundObjects && currentGame->usesRazorUnitRules()) speed = 15.36_fix;
    if(const auto p = flight(bulletID); p.step) {
        speed = FixPoint(p.step)*0.08_fix; // quarter-world units/step, 20Hz -> 62.5Hz
        detonationTimer = p.delay;
        damageRadius = bulletID == Bullet_LargeRocket ? deathHandBlastRadius
                     : bulletID == Bullet_DRocket ? 2*TILESIZE : TILESIZE;
    }
}


Bullet::~Bullet() {
    if(captureOriginID && currentGame)
        currentGame->getQuantBotMissionAuthority().effectEnded(captureOriginID);
}

void Bullet::save(OutputStream& stream) const
{
    stream.writeUint32(bulletID);

    stream.writeBool(airAttack);
    target.save(stream);
    stream.writeSint32(damage);

    stream.writeUint32(shooterID);
    stream.writeUint32(owner->getHouseID());

    stream.writeSint32(source.x);
    stream.writeSint32(source.y);
    stream.writeSint32(destination.x);
    stream.writeSint32(destination.y);
    stream.writeSint32(location.x);
    stream.writeSint32(location.y);
    stream.writeFixPoint(realX);
    stream.writeFixPoint(realY);

    stream.writeFixPoint(xSpeed);
    stream.writeFixPoint(ySpeed);

    stream.writeSint8(drawnAngle);
    stream.writeFixPoint(angle);

    provenance.save(stream);

    stream.writeSint16(detonationTimer);
    stream.writeUint16(projectileClock);
    stream.writeUint8(projectileHeading);
    stream.writeUint8(projectileAim);
    stream.writeSint8(projectileTurn);
    stream.writeSint32(projectileDistance);
    stream.writeSint32(projectileTargetPosition.x);
    stream.writeSint32(projectileTargetPosition.y);
}


void Bullet::blitToScreen() const
{
    SDL_Texture* tex = graphic[currentZoomlevel];
    int imageW = HighResTextureScale::logicalSizeFor(tex, getWidth(tex) / numFrames, currentZoomlevel);
    int imageH = HighResTextureScale::logicalSizeFor(tex, getHeight(tex), currentZoomlevel);

    if(screenborder->isInsideScreen( Coord(lround(realX), lround(realY)), Coord(imageW, imageH)) == false) {
        return;
    }

    SDL_Rect dest = calcSpriteDrawingRect(graphic[currentZoomlevel], screenborder->world2screenX(realX), screenborder->world2screenY(realY), numFrames, 1, HAlign::Center, VAlign::Center);

    if(bulletID == Bullet_Sonic || bulletID == Bullet_SonicTrike) {
        static const int shimmerOffset[]  = { 1, 3, 2, 5, 4, 3, 2, 1 };

        SDL_Texture* shimmerMaskTex = pGFXManager->getZoomedObjPic(ObjPic_Bullet_Sonic, currentZoomlevel);
        SDL_Rect source = dest;
        int shimmerOffsetIndex = ((currentGame->getGameCycleCount() + getBulletID()) % 24)/3;
        source.x += shimmerOffset[shimmerOffsetIndex%8]*2;

        if(currentGame != nullptr && currentGame->isShimmerBatchActive()) {
            currentGame->queueShimmer(shimmerMaskTex, source, dest);
            return;
        }

        SDL_Texture* shimmerTex = pGFXManager->getZoomedObjPic(ObjPic_Bullet_SonicTemp, currentZoomlevel);

        // switch to texture 'shimmerTex' for rendering; the shimmer samples the
        // target the map is being drawn into (the offscreen zoom board between sprite levels)
        SDL_Texture* oldRenderTarget = SDL_GetRenderTarget(renderer);
        SDL_Texture* const sceneTex = oldRenderTarget != nullptr ? oldRenderTarget : screenTexture;
        SDL_SetRenderTarget(renderer, shimmerTex);

        // copy complete mask
        // contains solid black (0,0,0,255) for pixels to take from screen
        // and transparent (0,0,0,0) for pixels that should not be copied over
        SDL_SetTextureBlendMode(shimmerMaskTex, SDL_BLENDMODE_NONE);
        SDL_RenderCopy(renderer, shimmerMaskTex, nullptr, nullptr);
        SDL_SetTextureBlendMode(shimmerMaskTex, SDL_BLENDMODE_BLEND);

        // now copy r,g,b colors from screen but don't change alpha values in mask
        SDL_SetTextureBlendMode(sceneTex, SDL_BLENDMODE_ADD);
        SDL_RenderCopy(renderer, sceneTex, &source, nullptr);
        SDL_SetTextureBlendMode(sceneTex, SDL_BLENDMODE_NONE);

        // switch back to old rendering target (from texture 'shimmerTex')
        SDL_SetRenderTarget(renderer, oldRenderTarget);

        // now blend shimmerTex to screen (= make use of alpha values in mask)
        SDL_SetTextureBlendMode(shimmerTex, SDL_BLENDMODE_BLEND);
        SDL_RenderCopy(renderer, shimmerTex, nullptr, &dest);
    } else {
        SDL_Texture* pBulletGraphic = graphic[currentZoomlevel];
        SDL_Rect source = calcSpriteSourceRect(pBulletGraphic, (numFrames > 1) ? drawnAngle: 0, numFrames);
        if(bulletID == Bullet_Flame) {
            SDL_SetTextureColorMod(pBulletGraphic, 255, 125, 35);
            SDL_RenderCopy(renderer, pBulletGraphic, &source, &dest);
            SDL_SetTextureColorMod(pBulletGraphic, 255, 255, 255);
        } else if(GFXManager::isHighResStyle() && numFrames == 1) {
            // Orient single-frame High Res artillery shells & tracer rounds along flight velocity!
            const double vx = xSpeed.toDouble();
            const double vy = ySpeed.toDouble();
            const double deg = (vx != 0.0 || vy != 0.0)
                ? (std::atan2(vy, vx) * 180.0 / 3.14159265358979323846)
                : (-angle.toDouble() * 45.0);
            SDL_RenderCopyEx(renderer, pBulletGraphic, &source, &dest, deg, nullptr, SDL_FLIP_NONE);
        } else {
            SDL_RenderCopy(renderer, pBulletGraphic, &source, &dest);
        }
    }
}


// Preserve Dynasty's movement-before-aim-before-rotation order. The clocks are
// independent of rendering and game-speed preferences, like the unit clocks.
void Bullet::updateDynastyProjectile()
{
    const auto parameters = flight(bulletID);
    bool trooperAntiAir = false;
    if(bulletID == Bullet_SmallRocket && airAttack && Trooper::antiAirRuleActive()) {
        // Firing-time attribution survives shooter death and ownership changes.
        // Older shots can still identify their source while that object is alive.
        Uint32 item = provenance.sourceItemID;
        if(item == NONE_ID) {
            const auto* shooter = currentGame->getObjectManager().getObject(shooterID);
            if(shooter) item = shooter->getItemID();
        }
        trooperAntiAir = item == Unit_Trooper || item == Unit_Troopers
            || item == Unit_Troopers5 || item == Unit_FlameTrooper;
    }
    // City Plane Defence: a turret's and a Launcher's rocket fly to where they meet a city
    // airplane and go off on touching it. The Launcher's used to fly to where the plane had been
    // and had no test against aircraft at all (Stefan, 2026-11-23: "rockets fired at them seem to
    // go right through them").
    const bool tracksCityPlane = (bulletID == Bullet_TurretRocket
                                  || (bulletID == Bullet_Rocket && AmbientAirplane::rocketsHitPlanes()))
        && currentGame->getGameInitSettings().getGameOptions().cityPlaneDefence;
    const bool razor = currentGame->usesRazorUnitRules();
    for(int elapsed=0; elapsed<48; ++elapsed) {
        // The hack's rocket stays on the launcher for one step, which counts towards its steering time.
        const bool launching = projectileDistance == kNotLaunched && razor;
        if(launching && projectileClock % 150 == 0) {
            projectileDistance = kNotLaunched - 1;
            if(detonationTimer > 0) --detonationTimer;
        } else if(projectileClock % 150 == 0) {
            const Coord previous(lround(realX*4), lround(realY*4));
            const auto* liveTarget = trooperAntiAir ? target.getObjPointer() : nullptr;
            const bool tracksTrooperTarget = liveTarget
                && liveTarget->getHealth() > 0 && liveTarget->isAFlyingUnit();
            if(tracksTrooperTarget) destination = liveTarget->getCenterPoint();
            // A rocket chasing a city airplane goes off once it is farther from where it was
            // fired than a Rocket Turret reaches against aircraft; it used to follow a plane
            // flying away across the whole map (CityAircraft::kRocketChaseRangeFactor).
            const auto* chased = (tracksCityPlane || tracksTrooperTarget) ? target.getObjPointer() : nullptr;
            const int chaseRange4 = (chased && chased->getItemID() == Unit_AmbientAirplane)
                ? AmbientAirplane::rocketChaseRange4(owner->getHouseID()) : 0;
            if(chaseRange4 > 0 && DynastyProjectile::distance(source*4, previous) > chaseRange4) {
                destroy();
                return;
            }
            // City Plane Defence: a turret rocket flies to where it and the city airplane meet,
            // solved again at every movement step, and does not go off before it gets there,
            // as long as that point is inside the chase range.
            bool tracksPlane = false;
            Coord meetingPoint;
            if(tracksCityPlane) {
                const auto* object = target.getObjPointer();
                if(object && object->getItemID() == Unit_AmbientAirplane && object->getHealth() > 0) {
                    const auto meet = static_cast<const AmbientAirplane*>(object)->rocketIntercept(previous, bulletID);
                    if(meet.possible && DynastyProjectile::distance(source*4, meet.point) <= chaseRange4) {
                        tracksPlane = true;
                        meetingPoint = meet.point;
                        destination = meet.point/4;
                    }
                }
            }
            const bool tracks = tracksTrooperTarget || tracksPlane;
            const Coord goal = tracksPlane ? meetingPoint : destination*4;
            const int slack = razor ? currentGame->megaDriveRules().stepSlack : 16;
            const auto step = std::min(parameters.step, DynastyProjectile::distance(previous, goal)+slack);
            const auto position = DynastyProjectile::move(previous, projectileHeading, step);
            xSpeed = FixPoint(position.x-previous.x)*0.08_fix;
            ySpeed = FixPoint(position.y-previous.y)*0.08_fix;
            realX = FixPoint(position.x)/4;
            realY = FixPoint(position.y)/4;
            location = Coord(floor(realX/TILESIZE), floor(realY/TILESIZE));
            if(!currentGameMap->tileExists(location)) {
                bulletList.remove(this);
                delete this;
                return;
            }
            if(!trooperAntiAir) liveTarget = target.getObjPointer();
            // A rocket fired at a city airplane also goes off on another enemy plane it touches on
            // its way; with ten bombers a house they fly in streams and the rocket used to pass
            // through every plane but its own. The lowest object ID wins a tie (the registry has
            // no fixed order).
            if(chaseRange4 > 0 && AmbientAirplane::rocketsHitPlanes()) {
                const AmbientAirplane* touched = nullptr;
                int touchedAt = 0;
                for(const AmbientAirplane* plane : AmbientAirplane::all()) {
                    if(plane == chased || plane->getHealth() <= 0 || !plane->isActive()
                       || plane->getOwner()->getTeamID() == owner->getTeamID()
                       || (touched != nullptr && plane->getObjectID() > touched->getObjectID())) continue;
                    const int at = plane->touchedBy(previous, position);
                    if(at < 0) continue;
                    touched = plane;
                    touchedAt = at;
                }
                if(touched != nullptr) {
                    realX = FixPoint(previous.x+int((position.x-previous.x)*Sint64(touchedAt)/1024))/4;
                    realY = FixPoint(previous.y+int((position.y-previous.y)*Sint64(touchedAt)/1024))/4;
                    destroy(touched->getObjectID());
                    return;
                }
            }
            const bool launcherAtPlane = bulletID == Bullet_Rocket && tracksCityPlane && liveTarget
                && liveTarget->getItemID() == Unit_AmbientAirplane;
            if((bulletID == Bullet_TurretRocket || bulletID == Bullet_DRocket || tracksTrooperTarget || launcherAtPlane)
               && liveTarget && liveTarget->getHealth() > 0
               && liveTarget->isAFlyingUnit()
               && !razor) {    // the hack's rockets have no proximity fuse
                const Coord targetNow = liveTarget->getCenterPoint()*4;
                // A narrow physical intercept compensates for 20Hz missiles crossing
                // 62.5Hz aircraft between samples. Work in relative motion, so crossing
                // the same place at different times does not count as a collision.
                // This is an intentional anti-air extension to Dynasty, not its
                // old destination snap or full-radius ornithopter damage bonus.
                const Coord a = previous-projectileTargetPosition;
                const Coord d = (position-targetNow)-a;
                const Sint64 length = Sint64(d.x)*d.x+Sint64(d.y)*d.y;
                const Sint64 projection = -(Sint64(a.x)*d.x+Sint64(a.y)*d.y);
                const Sint64 t = length ? std::clamp<Sint64>(projection*1024/length,0,1024) : 0;
                const Sint64 dx = Sint64(a.x)*1024+Sint64(d.x)*t;
                const Sint64 dy = Sint64(a.y)*1024+Sint64(d.y)*t;
                projectileTargetPosition = targetNow;
                if(dx*dx+dy*dy <= Sint64(32*1024)*(32*1024)) { // one eighth of a tile
                    realX = FixPoint(previous.x+int((position.x-previous.x)*t/1024))/4;
                    realY = FixPoint(previous.y+int((position.y-previous.y)*t/1024))/4;
                    if(bulletID == Bullet_TurretRocket)
                        currentGame->combatStats.turretRocketsProximityDetonated++;
                    destroy(liveTarget->getObjectID());
                    return;
                }
            }
            const int distance = DynastyProjectile::distance(position, goal);
            if(!tracks && (distance < 16 || distance > projectileDistance)
               && (detonationTimer == 0 || bulletID == Bullet_TurretRocket)) {
                if(bulletID == Bullet_TurretRocket && target.getObjPointer()
                   && isOrnithopterUnit(target.getObjPointer()->getItemID()))
                    currentGame->combatStats.turretRocketsProximityDetonated++;
                // Always explode at the actual missile position. Never snap to a target.
                destroy();
                return;
            }
            projectileDistance = distance;
            // Precise/armed trooper rockets must keep steering after the old
            // detonation counter reaches zero, rather than flying at a stale point.
            if(detonationTimer > 0 || tracks) {
                Coord aim = goal;
                const auto* object = target.getObjPointer();
                if(!tracksPlane && object && object->getHealth() > 0 && object->isAFlyingUnit())
                    aim = object->getCenterPoint()*4;
                projectileAim = DynastyProjectile::direction(position, aim) & 255;
                // Signed orientation arithmetic matches Unit_SetOrientation,
                // including its exact half-turn tie choice.
                int difference = static_cast<Sint8>(projectileAim) - static_cast<Sint8>(projectileHeading);
                projectileTurn = projectileAim == projectileHeading ? 0 :
                    (((difference > -128 && difference < 0) || difference > 128) ? -parameters.turn : parameters.turn);
                if(detonationTimer > 0) --detonationTimer;
            }
        }
        // The hack's rockets turn 30 times a second (ROM: every second frame), Dynasty's 15 times.
        if(projectileClock % (razor ? 100 : 200) == 0 && projectileTurn != 0) {
            int difference = int(projectileAim)-int(projectileHeading);
            if(difference > 128) difference -= 256;
            if(difference < -128) difference += 256;
            if(std::abs(projectileTurn) >= std::abs(difference)) {
                projectileHeading = projectileAim;
                projectileTurn = 0;
            } else {
                projectileHeading = (projectileHeading+projectileTurn+256)&255;
            }
        }
        projectileClock = (projectileClock+1)%600;
    }
    angle = (64-projectileHeading+256)&255;
    drawnAngle = lround(numFrames*angle/256)%numFrames;
}

bool Bullet::razorWave() const {
    return bulletID == Bullet_Sonic && currentGame->usesRazorUnitRules();
}

/// The Razor hack's sonic wave (ROM 0x1C41E): ten steps of three quarters of a tile, 20 a second. At the target it slows
/// down to a sixteenth of a tile and gains speed again. Each step hurts whatever stands on the wave's own tile, friend or
/// foe, with a quarter of the weapon's damage, less one for every step before it. It passes over walls.
void Bullet::updateRazorWave()
{
    const MegaDriveRules& rules = currentGame->megaDriveRules();
    const MegaDriveHack hack = ModManager::instance().getMegaDriveHack();
    for(int elapsed = 0; elapsed < 48; ++elapsed) {
        const bool stepNow = projectileClock % 150 == 0;
        projectileClock = (projectileClock+1) % 600;
        if(!stepNow) continue;
        const Coord previous(lround(realX*4), lround(realY*4));
        const int step = std::min(rules.sonicStep, DynastyProjectile::distance(previous, destination*4)+rules.sonicStepSlack);
        const Coord position = DynastyProjectile::move(previous, projectileHeading, step);
        realX = FixPoint(position.x)/4;
        realY = FixPoint(position.y)/4;
        location = Coord(floor(realX/TILESIZE), floor(realY/TILESIZE));
        if(!currentGameMap->tileExists(location)) {
            destroy();
            return;
        }
        const int strength = (damage - (kRazorWaveSteps - detonationTimer))/4 + 1;
        Tile* tile = currentGameMap->getTile(location);
        ObjectBase* hit = tile->hasAGroundObject() ? tile->getGroundObject() : nullptr;
        if(hit != nullptr && hit->isAUnit()) {
            if(!hackUnitResistsSonic(hack, hit->getItemID()))
                hit->handleDamage(RazorMissionRules::scaleUnitDamage(strength, bulletID, Unit_SonicTank, *static_cast<UnitBase*>(hit)),
                                  shooterID, owner, provenance);
        } else if(hit != nullptr && hit->getItemID() != Structure_Wall) {
            hit->handleDamage(strength, shooterID, owner, provenance);
        }
        if(--detonationTimer <= 0) {
            destroy();
            return;
        }
    }
}

void Bullet::update()
{
    if(razorWave()) {
        updateRazorWave();
        return;
    }
    if(flight(bulletID).step) {
        updateDynastyProjectile();
        return;
    }
    if(bulletID == Bullet_Flame) {

        // Mod flame compatibility: track ornithopters while retaining the old fuse.
        ObjectBase* pTarget = target.getObjPointer();
        
        if(pTarget != nullptr && isOrnithopterUnit(pTarget->getItemID())) {
            // Track the moving ornithopter's current position (for both steering AND proximity check)
            destination = pTarget->getCenterPoint();
        }
        // Carryalls & ground targets: use the static scattered destination (no tracking)

        FixPoint angleToDestinationRad = destinationAngleRad(Coord(lround(realX), lround(realY)), destination);
        FixPoint angleToDestination = RadToDeg256(angleToDestinationRad);

        FixPoint angleDifference = angleToDestination - angle;
        if(angleDifference > 128) {
            angleDifference -= 256;
        } else if(angleDifference < -128) {
            angleDifference += 256;
        }

        // Legacy mod rate: 4.5 angle units (256 per revolution) per cycle.
        static const FixPoint turnSpeed = 4.5_fix;

        if(angleDifference >= turnSpeed) {
            angleDifference = turnSpeed;
        } else if(angleDifference <= -turnSpeed) {
            angleDifference = -turnSpeed;
        }

        angle += angleDifference;

        if(angle < 0) {
            angle += 256;
        } else if(angle >= 256) {
            angle -= 256;
        }

        xSpeed = speed * FixPoint::cos(Deg256ToRad(angle));
        ySpeed = speed * -FixPoint::sin(Deg256ToRad(angle));

        drawnAngle = lround(numFrames*angle/256) % numFrames;
    } else if(bulletID == Bullet_Heal || bulletID == Bullet_Slow) {

        // Mod healing projectiles follow their live target.
        ObjectBase* pTarget = target.getObjPointer();
        
        if(pTarget != nullptr) {
            // Update destination to track the moving target's current position
            destination = pTarget->getCenterPoint();
        }
        // If target destroyed, continue to last known position (destination unchanged)

        FixPoint angleToDestinationRad = destinationAngleRad(Coord(lround(realX), lround(realY)), destination);
        FixPoint angleToDestination = RadToDeg256(angleToDestinationRad);

        FixPoint angleDifference = angleToDestination - angle;
        if(angleDifference > 128) {
            angleDifference -= 256;
        } else if(angleDifference < -128) {
            angleDifference += 256;
        }

        // Legacy mod rate: 4.5 angle units (256 per revolution) per cycle.
        static const FixPoint turnSpeed = 4.5_fix;

        if(angleDifference >= turnSpeed) {
            angleDifference = turnSpeed;
        } else if(angleDifference <= -turnSpeed) {
            angleDifference = -turnSpeed;
        }

        angle += angleDifference;

        if(angle < 0) {
            angle += 256;
        } else if(angle >= 256) {
            angle -= 256;
        }

        xSpeed = speed * FixPoint::cos(Deg256ToRad(angle));
        ySpeed = speed * -FixPoint::sin(Deg256ToRad(angle));

        drawnAngle = lround(numFrames*angle/256) % numFrames;
    }


    FixPoint oldDistanceToDestination = distanceFrom(realX, realY, destination.x, destination.y);

    realX += xSpeed;  //keep the bullet moving by its current speeds
    realY += ySpeed;
    location.x = floor(realX/TILESIZE);
    location.y = floor(realY/TILESIZE);

    if((location.x < -5) || (location.x >= currentGameMap->getSizeX() + 5) || (location.y < -5) || (location.y >= currentGameMap->getSizeY() + 5)) {
        // it's off the map => delete it
        bulletList.remove(this);
        delete this;
        return;
    } else {
        FixPoint newDistanceToDestination = distanceFrom(realX, realY, destination.x, destination.y);

        if(detonationTimer > 0) {
            detonationTimer--;
        }

        if(bulletID == Bullet_Sonic || bulletID == Bullet_SonicTrike) {

            if(detonationTimer == 0) {
                destroy();
                return;
            }

            const int sourceUnit = (bulletID == Bullet_SonicTrike) ? Unit_SonicTrike : Unit_SonicTank;
            const int sonicDuration = (bulletID == Bullet_SonicTrike) ? 28 : 45;
            FixPoint weaponDamage = ModManager::instance().isTornieFamilyContentActive()
                ? damage : currentGame->objectData.data[sourceUnit][owner->getHouseID()].weapondamage;

            FixPoint startDamage = (weaponDamage / 4 + 1) / 4.5_fix;
            FixPoint endDamage = ((weaponDamage-9) / 4 + 1) / 4.5_fix;

            FixPoint damageDecrease = - (startDamage-endDamage)/(sonicDuration * 2 * speed);
            FixPoint dist = distanceFrom(source.x, source.y, realX, realY);

            FixPoint currentDamage = dist*damageDecrease + startDamage;

            Coord realPos = Coord(lround(realX), lround(realY));
            currentGameMap->damage(shooterID, owner, realPos, bulletID, currentDamage/2, damageRadius, false, true, NONE_ID, provenance);

            realX += xSpeed;  //keep the bullet moving by its current speeds
            realY += ySpeed;

            realPos = Coord(lround(realX), lround(realY));
            currentGameMap->damage(shooterID, owner, realPos, bulletID, currentDamage/2, damageRadius, false, true, NONE_ID, provenance);
        } else if( explodesAtGroundObjects
                    && currentGameMap->tileExists(location)
                    && currentGameMap->getTile(location)->hasAGroundObject()
                    && currentGameMap->getTile(location)->getGroundObject()->isAStructure()
                    // In the Mega Drive hack only walls stop a shell on its way; it flies over every other building.
                    && (currentGameMap->getTile(location)->getGroundObject()->getItemID() == Structure_Wall
                        || !ModManager::instance().isMegaDriveContentActive())
                    && ((bulletID != Bullet_ShellTurret) || (currentGameMap->getTile(location)->getGroundObject()->getOwner() != owner))) {
            destroy();
            return;
        }

        if(oldDistanceToDestination < newDistanceToDestination || newDistanceToDestination < 4)  {

            if(bulletID == Bullet_Flame) {
                // Check if targeting a flying unit
                ObjectBase* pTarget = target.getObjPointer();
                bool isAirTarget = (pTarget != nullptr && pTarget->isAFlyingUnit());
                
                if(isAirTarget) {
                    // Preserve the mod flame air-impact behavior.
                    // Scatter was already applied at launch, tracking during flight
                    destroy();
                    return;
                } else {
                    // v0.96.4: Ground targets only detonate if timer has expired
                    // This creates the point-blank miss behavior
                    if(detonationTimer == 0) {
                destroy();
                return;
                    }
                }
            } else {
                realX = destination.x;
                realY = destination.y;
                destroy();
                return;
            }
        }

    }
}


void Bullet::destroy(Uint32 interceptedAirUnit)
{
    const InfantryBalance::ImpactScope impact(target.getObjectID());
    Coord position = Coord(lround(realX), lround(realY));

    int houseID = owner->getHouseID();

    if(currentGame->usesRazorUnitRules() && !airAttack
       && (bulletID == Bullet_ShellSmall || bulletID == Bullet_ShellMedium
           || bulletID == Bullet_ShellLarge || bulletID == Bullet_ShellTurret
           || bulletID == Bullet_Rocket || bulletID == Bullet_TurretRocket
           || bulletID == Bullet_SmallRocket || bulletID == Bullet_LargeRocket)) {
        const Coord tilePos(position.x / TILESIZE, position.y / TILESIZE);
        if(currentGameMap->tileExists(tilePos)) {
            Tile* tile = currentGameMap->getTile(tilePos);
            if(tile->isSpice()) {
                // One density step: thick spice becomes thin, thin spice becomes sand. As in the ROM, the thick
                // spice beside a tile that goes becomes thin with it, so that a hole never borders on thick spice.
                constexpr int thin = RANDOMTHICKSPICEMIN * 6 - 1;
                if(tile->isThickSpice()) {
                    tile->setSpice(thin);
                } else {
                    for(const Coord& offset : {Coord(1, 0), Coord(-1, 0), Coord(0, 1), Coord(0, -1)}) {
                        const Coord beside = tilePos + offset;
                        if(currentGameMap->tileExists(beside) && currentGameMap->getTile(beside)->isThickSpice())
                            currentGameMap->getTile(beside)->setSpice(thin);
                    }
                    tile->setSpice(0);
                }
            }
        }
    }

    // Sounds are placed by tile. A mod that has its own sound for this projectile replaces the usual one.
    const bool modImpact = soundPlayer->playModImpactSoundAt(bulletID, provenance.sourceItemID, position/TILESIZE);
    const auto impactSound = [&](Sound_enum sound) {
        if(!modImpact) soundPlayer->playSoundAt(sound, position/TILESIZE);
    };

    switch(bulletID) {
        case Bullet_Slow: {
            if(ModManager::instance().isTornieFamilyContentActive()) {
                // The impact cloud slows allies too, including forced targets.
                for(auto* unit : unitList) {
                    if(unit->getHealth() > 0 && distanceFrom(unit->getCenterPoint(), position) <= TILESIZE/2) unit->applySlow();
                }
            }
            impactSound(Sound_ExplosionGas);
            currentGame->getExplosionList().push_back(new Explosion(Explosion_Gas, position, houseID));
        } break;
        case Bullet_DRocket: {
            currentGameMap->damage(shooterID, owner, position, bulletID, damage, damageRadius, airAttack, true, interceptedAirUnit, provenance, captureOrigin);
            impactSound(Sound_ExplosionGas);
            currentGame->getExplosionList().push_back(new Explosion(Explosion_Gas,position,houseID));
        } break;

                case Bullet_Heal: {
            ObjectBase* pTarget = target.getObjPointer();
            if(pTarget != nullptr && pTarget->getHealth() > 0
                    && pTarget->getHealth() < pTarget->getMaxHealth()
                    && pTarget->getOwner()->getTeamID() == owner->getTeamID()) {
                pTarget->setHealth(std::min(FixPoint(pTarget->getMaxHealth()), pTarget->getHealth() + FixPoint(damage)));
            }
            impactSound(Sound_ExplosionGas);
            currentGame->getExplosionList().push_back(new Explosion(Explosion_Gas, position, houseID));
        } break;
        case Bullet_Napalm: {
            if(ModManager::instance().isTornieFamilyContentActive()) {
                impactSound(Sound_ExplosionLarge);
                for(int y = -1; y <= 1; ++y) {
                    for(int x = -1; x <= 1; ++x) {
                        const Coord fire(position.x + x*TILESIZE, position.y + y*TILESIZE);
                        currentGameMap->damage(shooterID, owner, fire, Bullet_Flame, damage, TILESIZE/2, false, true, NONE_ID, provenance);
                        currentGame->getExplosionList().push_back(
                            new Explosion(Explosion_FlameImpact, fire, houseID, shooterID, 6, TILESIZE/2, provenance));
                    }
                }
            }
        } break;
case Bullet_LargeRocket: {
            AchievementEvents::beginMissileImpact(owner, shooterID);
            impactSound(Sound_ExplosionLarge);
            detonateDeathHand(shooterID, owner, position, damage, airAttack, provenance);
            AchievementEvents::endMissileImpact();
        } break;

        case Bullet_Rocket:
        case Bullet_TurretRocket:
        case Bullet_SmallRocket: {
            currentGameMap->damage(shooterID, owner, position, bulletID, damage, damageRadius, airAttack, true, interceptedAirUnit, provenance);
            currentGame->getExplosionList().push_back(new Explosion(Explosion_Small,position,houseID));
        } break;

        case Bullet_Flame: {
            currentGameMap->damage(shooterID, owner, position, bulletID, damage, damageRadius, false, true, NONE_ID, provenance);
            impactSound(Sound_ExplosionSmall);
            const int persistentDamage = std::max(1, damage / 10);
            currentGame->getExplosionList().push_back(
                new Explosion(Explosion_FlameImpact, position, houseID, shooterID, persistentDamage, damageRadius, provenance));

            for(int i = 0; i < 2; i++) {
                Coord flamePos = position;
                flamePos.x += currentGame->randomGen.rand(-TILESIZE/3, TILESIZE/3);
                flamePos.y += currentGame->randomGen.rand(-TILESIZE/3, TILESIZE/3);
                currentGame->getExplosionList().push_back(new Explosion(Explosion_FlameImpactVisual, flamePos, houseID));
            }
        } break;

        case Bullet_ShellSmall: {
            currentGameMap->damage(shooterID, owner, position, bulletID, damage, damageRadius, airAttack, true, NONE_ID, provenance);
            currentGame->getExplosionList().push_back(new Explosion(Explosion_ShellSmall,position,houseID));
        } break;

        case Bullet_ShellMedium: {
            currentGameMap->damage(shooterID, owner, position, bulletID, damage, damageRadius, airAttack, true, NONE_ID, provenance);
            currentGame->getExplosionList().push_back(new Explosion(Explosion_ShellMedium,position,houseID));
        } break;

        case Bullet_ShellLarge: {
            currentGameMap->damage(shooterID, owner, position, bulletID, damage, damageRadius, airAttack, true, NONE_ID, provenance);
            currentGame->getExplosionList().push_back(new Explosion(Explosion_ShellLarge,position,houseID));
        } break;

        case Bullet_ShellTurret: {
            currentGameMap->damage(shooterID, owner, position, bulletID, damage, damageRadius, airAttack, true, NONE_ID, provenance);
            currentGame->getExplosionList().push_back(new Explosion(Explosion_ShellMedium,position,houseID));
        } break;

        case Bullet_Bomb: {
            const ObjectBase* building = nullptr;
            if(const Tile* tile = currentGameMap->tileExists(position.x/TILESIZE, position.y/TILESIZE)
                   ? currentGameMap->getTile(position.x/TILESIZE, position.y/TILESIZE) : nullptr;
               tile != nullptr && tile->hasAGroundObject() && tile->getGroundObject()->isAStructure()
               && tile->getGroundObject()->getHealth() > 0) {
                building = tile->getGroundObject();
            }
            if(building != nullptr && building->getOwner()->getTeamID() != owner->getTeamID()) {
                // The bombed house notes where and when (House::noteBombHit); its QuantBot answers
                // with Rocket Turrets spread through the city (AirRaidTurrets). Noted here, because
                // the plane may be gone before its bomb lands and the damager cannot be asked then.
                House* bombed = currentGame->getHouse(building->getOwner()->getHouseID());
                // For the match tables: what the house had to shoot with when its first bomb landed.
                if(bombed->getAirRaid().lastHitCycle == 0)
                    SDL_Log("CITY_FIRST_BOMB: house=%d rocket_turrets=%d gun_turrets=%d cycle=%u", bombed->getHouseID(),
                            bombed->getNumItems(Structure_RocketTurret), bombed->getNumItems(Structure_GunTurret),
                            currentGame->getGameCycleCount());
                bombed->noteBombHit(position.x/TILESIZE, position.y/TILESIZE, currentGame->getGameCycleCount());
            }
            // The buildings of other teams the blast can reach, a direct hit or the heavy bomb's
            // splash: one line for each it destroys, for the match tables
            // (tests/ai/city-plane-report.py).
            struct InReach { Uint32 id; int house; int item; int price; };
            std::vector<InReach> inReach;
            for(const StructureBase* structure : structureList) {
                if(structure->getHealth() <= 0 || structure->getOwner()->getTeamID() == owner->getTeamID()) continue;
                const Coord topLeft = structure->getLocation() * TILESIZE;
                const Coord bottomRight = topLeft + structure->getStructureSize() * TILESIZE;
                if(position.x < topLeft.x - damageRadius || position.y < topLeft.y - damageRadius
                   || position.x >= bottomRight.x + damageRadius || position.y >= bottomRight.y + damageRadius) continue;
                inReach.push_back({structure->getObjectID(), structure->getOwner()->getHouseID(), static_cast<int>(structure->getItemID()),
                                   currentGame->objectData.data[structure->getItemID()][structure->getOriginalHouseID()].price});
            }
            // The ground units the blast can reach, any team (CITY_PLANE_UNIT_KILL).
            const auto units = watchGroundUnits(position, damageRadius + TILESIZE);
            currentGameMap->damage(shooterID, owner, position, bulletID, damage, damageRadius, false, true, NONE_ID, provenance);
            for(const InReach& before : inReach) {
                const ObjectBase* hit = currentGame->getObjectManager().getObject(before.id);
                if(hit != nullptr && hit->getHealth() > 0) continue;
                std::string name = getItemNameByID(before.item);
                std::replace(name.begin(), name.end(), ' ', '_');
                SDL_Log("CITY_PLANE_KILL: house=%d object=%u target_house=%d target_item=%d target_name=%s price=%d cycle=%u",
                        houseID, shooterID, before.house, before.item, name.c_str(), before.price,
                        currentGame->getGameCycleCount());
            }
            logCityPlaneUnitKills(units, shooterID, houseID, owner->getTeamID(), "bomb");
            if(currentGame->getGameInitSettings().getGameOptions().cityPlaneCarpetBombing) {
                // The stick's heavy bomb: the large building explosion drawn four tiles wide.
                soundPlayer->playSoundAt(Sound_ExplosionLarge, position/TILESIZE);
                currentGame->getExplosionList().push_back(new Explosion(Explosion_Bomb,position,houseID));
            } else {
                soundPlayer->playSoundAt(Sound_ExplosionMedium, position/TILESIZE);
                const auto explosionID = currentGame->randomGen.getRandOf({Explosion_Medium1,Explosion_Medium2});
                currentGame->getExplosionList().push_back(new Explosion(explosionID,position,houseID));
            }
        } break;

        case Bullet_SonicTrike: {
            // The Sonic Trike's wave leaves a crater where it was aimed; the Sonic Tank's does not.
            if(currentGame->usesRazorUnitRules()) currentGameMap->leaveCrater(destination/TILESIZE);
        } break;

        case Bullet_Sonic:
        case Bullet_Sandworm:
        default: {
            // do nothing
        } break;
    }

    bulletList.remove(this);
    delete this;
}

std::vector<Bullet::WatchedUnit> Bullet::watchGroundUnits(const Coord& at, int reach)
{
    std::vector<WatchedUnit> watched;
    for(const UnitBase* unit : unitList) {
        if(unit->getHealth() <= 0 || unit->isAFlyingUnit() || !unit->isActive()) continue;
        const Coord centre = unit->getCenterPoint();
        if(std::abs(centre.x - at.x) > reach || std::abs(centre.y - at.y) > reach) continue;
        watched.push_back({unit->getObjectID(), unit->getOwner()->getHouseID(), unit->getOwner()->getTeamID(),
                           static_cast<int>(unit->getItemID()),
                           currentGame->objectData.data[unit->getItemID()][unit->getOriginalHouseID()].price});
    }
    return watched;
}

void Bullet::logCityPlaneUnitKills(const std::vector<WatchedUnit>& watched, Uint32 planeID, int planeHouse,
                                   int planeTeam, const char* source)
{
    for(const WatchedUnit& before : watched) {
        const ObjectBase* unit = currentGame->getObjectManager().getObject(before.id);
        if(unit != nullptr && unit->getHealth() > 0) continue;
        std::string name = getItemNameByID(before.item);
        std::replace(name.begin(), name.end(), ' ', '_');
        SDL_Log("CITY_PLANE_UNIT_KILL: house=%d object=%u target_house=%d target_item=%d target_name=%s price=%d "
                "own=%d source=%s cycle=%u", planeHouse, planeID, before.house, before.item, name.c_str(), before.price,
                before.team == planeTeam ? 1 : 0, source, currentGame->getGameCycleCount());
    }
}

void Bullet::detonateDeathHand(Uint32 shooterID, House* owner, const Coord& impact, int damage, bool air,
                               const DeviationReward::Provenance& provenance, bool shake)
{
    const int houseID = owner->getHouseID();
    for(int i = 0; i < DynastyProjectile::deathHandBlastCentres; ++i) {
        const Coord position(impact.x + DynastyProjectile::deathHandBlastX[i],
                             impact.y + DynastyProjectile::deathHandBlastY[i]);
        if(position.x < 0 || position.y < 0 || position.x >= currentGameMap->getSizeX()*TILESIZE
           || position.y >= currentGameMap->getSizeY()*TILESIZE) continue;
        // The Mega Drive hacks' Death Hand has one strong blast in the middle.
        const int blast = i > 0 && currentGame->usesRazorUnitRules() ? damage*currentGame->megaDriveRules().deathHandOthers
                                                                          /currentGame->megaDriveRules().deathHandCentre : damage;
        currentGameMap->damage(shooterID, owner, position, Bullet_LargeRocket, blast, deathHandBlastRadius,
                               air, true, NONE_ID, provenance);
        const auto explosionID = currentGame->randomGen.getRandOf({Explosion_Large1,Explosion_Large2});
        currentGame->getExplosionList().push_back(new Explosion(explosionID,position,houseID));
        if(shake) screenborder->shakeScreen(22);
    }
}
