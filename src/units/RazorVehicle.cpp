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

#include <units/RazorVehicle.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <House.h>
#include <Game.h>
#include <Map.h>
#include <Explosion.h>
#include <ScreenBorder.h>
#include <SoundPlayer.h>
#include <misc/RazorMissionRules.h>
#include <mod/MegaDriveRules.h>
#include <mod/ModManager.h>
#include <units/RazorMovement.h>

namespace {
// Classic graphics put the turret on a vanilla hull, at the offsets of the Launcher and of the Siege Tank.
constexpr int kLauncherOffset[NUM_ANGLES][2] = {{0,-12}, {0,-8}, {0,-8}, {0,-8}, {0,-12}, {0,-8}, {0,-8}, {0,-8}};
constexpr int kSiegeTankOffset[NUM_ANGLES][2] = {{8,-12}, {0,-20}, {0,-20}, {-4,-20}, {-8,-12}, {-8,-4}, {-4,-12}, {8,-4}};

void blitSprite(SDL_Texture* sheet, int angle, FixPoint worldX, FixPoint worldY) {
    const SDL_Rect source = calcSpriteSourceRect(sheet, angle, NUM_ANGLES);
    const SDL_Rect dest = calcSpriteDrawingRect(sheet, screenborder->world2screenX(worldX), screenborder->world2screenY(worldY),
                                                NUM_ANGLES, 1, HAlign::Center, VAlign::Center);
    SDL_RenderCopy(renderer, sheet, &source, &dest);
}
}

RazorTank::RazorTank(House* newOwner, int unitType) : TankBase(newOwner) {
    RazorTank::init(unitType);

    setHealth(getMaxHealth());
}

RazorTank::RazorTank(InputStream& stream, int unitType) : TankBase(stream) {
    RazorTank::init(unitType);
}

void RazorTank::init(int unitType) {
    itemID = unitType;
    registerUnit();

    bulletType = Bullet_ShellLarge;

    switch(unitType) {
        case Unit_EliteSiegeTank:       // Wolverine
            numWeapons = 2;
            graphicID = ObjPic_WolverineBase;
            gunGraphicID = ObjPic_EliteSiegeTankGunTornie;
            break;
        case Unit_EliteLauncher:        // Full Version's Heavy MLRS
            numWeapons = 1;
            bulletType = Bullet_Rocket;
            graphicID = ObjPic_WolverineBase;
            gunGraphicID = ObjPic_EliteLauncherGunTornie;
            break;
        case Unit_ChemicalSiegeTank:    // Eradicator
            numWeapons = 1;
            graphicID = ObjPic_EradicatorBase;
            gunGraphicID = ObjPic_ChemicalSiegeTankGunTornie;
            break;
        default:                        // Rhino
            numWeapons = 1;
            graphicID = ObjPic_RhinoBase;
            gunGraphicID = ObjPic_FlameTankGunTornie;
            break;
    }
    graphic = pGFXManager->getObjPic(graphicID, getOwner()->getHouseID());
    turretGraphic = pGFXManager->getObjPic(gunGraphicID, getOwner()->getHouseID());

    numImagesX = NUM_ANGLES;
    numImagesY = 1;
}

RazorTank::~RazorTank() = default;

void RazorTank::blitToScreen() {
    if(GFXManager::usesRazorSheets()) {
        blitRazorTank();
        return;
    }
    const auto& offset = (itemID == Unit_FlameTank || itemID == Unit_EliteLauncher ? kLauncherOffset : kSiegeTankOffset)[drawnTurretAngle];
    blitSprite(graphic[currentZoomlevel], drawnAngle, realX, realY);
    blitSprite(turretGraphic[currentZoomlevel], drawnTurretAngle, realX + offset[0], realY + offset[1]);
    if(isBadlyDamaged()) drawSmoke(screenborder->world2screenX(realX), screenborder->world2screenY(realY));
}

bool RazorTank::canAttack(const ObjectBase* object) const {
    // The hack's Wolverine is an anti-aircraft tank as well.
    if(itemID == Unit_EliteSiegeTank && object != nullptr && object->isAFlyingUnit()) {
        return object->getOwner()->getTeamID() != owner->getTeamID() && object->isVisible(getOwner()->getTeamID());
    }
    return TankBase::canAttack(object);
}

void RazorTank::destroy() {
    if(currentGameMap->tileExists(location) && isVisible() && RazorMissionRules::wreckBlows(itemID)) {
        RazorMissionRules::blowUpWreck(*this, DeviationReward::liveProvenance(this, getOwner()));
    } else if(currentGameMap->tileExists(location) && isVisible()) {
        Coord realPos(lround(realX), lround(realY));
        Uint32 explosionID = currentGame->randomGen.getRandOf({Explosion_Medium1, Explosion_Medium2});
        currentGame->getExplosionList().push_back(new Explosion(explosionID, realPos, owner->getHouseID(), itemID));

        if(isVisible(getOwner()->getTeamID())) {
            screenborder->shakeScreen(18);
            soundPlayer->playSoundAt(Sound_ExplosionLarge, location);
        }
    }

    TankBase::destroy();
}

void RazorTank::playAttackSound() {
    soundPlayer->playSoundAt(bulletType == Bullet_Rocket ? Sound_Rocket : Sound_ExplosionSmall, location);
}

RazorVehicle::RazorVehicle(House* newOwner, int unitType) : TrackedUnit(newOwner) {
    RazorVehicle::init(unitType);

    setHealth(getMaxHealth());
}

RazorVehicle::RazorVehicle(InputStream& stream, int unitType) : TrackedUnit(stream) {
    RazorVehicle::init(unitType);
}

void RazorVehicle::init(int unitType) {
    itemID = unitType;
    registerUnit();

    numWeapons = 2;
    graphicID = ObjPic_Tank_Base;

    switch(unitType) {
        case Unit_EliteLauncher:        // Hurricane
            bulletType = Bullet_Rocket;
            gunGraphicID = ObjPic_EliteLauncherGunTornie;
            break;
        case Unit_SonicTrike:           // Stingray
            bulletType = Bullet_TurretRocket;
            gunGraphicID = ObjPic_SonicTrike;           // mods/Razor/data has its own sheet for this
            break;
        case Unit_ChemicalSiegeTank:    // Full Version's Annihilator
            bulletType = Bullet_SmallRocket;
            graphicID = ObjPic_EradicatorBase;
            gunGraphicID = ObjPic_ChemicalSiegeTankGunTornie;
            break;
        default:                        // Pitbull, on wheels
            tracked = false;
            bulletType = Bullet_SmallRocket;
            graphicID = ObjPic_RocketTrike;
            break;
    }
    graphic = pGFXManager->getObjPic(graphicID, getOwner()->getHouseID());
    if(gunGraphicID >= 0) turretGraphic = pGFXManager->getObjPic(gunGraphicID, getOwner()->getHouseID());

    numImagesX = NUM_ANGLES;
    numImagesY = 1;
}

RazorVehicle::~RazorVehicle() = default;

void RazorVehicle::refreshGraphics() {
    TrackedUnit::refreshGraphics();
    if(owner != nullptr && gunGraphicID >= 0 && pGFXManager != nullptr) {
        turretGraphic = pGFXManager->getObjPic(gunGraphicID, owner->getHouseID());
    }
}

void RazorVehicle::blitToScreen() {
    if(gunGraphicID < 0) {
        TrackedUnit::blitToScreen();
        return;
    }
    if(GFXManager::usesRazorSheets()) {
        blitWholeVehicle(turretGraphic[currentZoomlevel]);
        return;
    }
    const auto& offset = (itemID == Unit_ChemicalSiegeTank ? kSiegeTankOffset : kLauncherOffset)[drawnAngle];
    blitSprite(graphic[currentZoomlevel], drawnAngle, realX, realY);
    blitSprite(turretGraphic[currentZoomlevel], drawnAngle, realX + offset[0], realY + offset[1]);
    if(isBadlyDamaged()) drawSmoke(screenborder->world2screenX(realX), screenborder->world2screenY(realY));
}

void RazorVehicle::checkPos() {
    if(!crushes()) GroundUnit::checkPos();
    else TrackedUnit::checkPos();
}

bool RazorVehicle::canPass(int xPos, int yPos) const {
    return crushes() ? TrackedUnit::canPass(xPos, yPos) : GroundUnit::canPass(xPos, yPos);
}

bool RazorVehicle::crossesMountains() const {
    if(ModManager::instance().getMegaDriveHack() != MegaDriveHack::FullVersion) return false;
    const auto* data = RazorMovement::unit(itemID);
    return data != nullptr && RazorMovement::throttleOf(RazorMovementRomData::Mountain, data->column) != 0;
}

bool RazorVehicle::crushes() const {
    // Wheels crush nobody, nor does Full Version's Sandstorm (flag 0x20 of UNIT_INFO + 0x38).
    return itemID != Unit_RocketTrike
        && !(itemID == Unit_SonicTrike && ModManager::instance().getMegaDriveHack() == MegaDriveHack::FullVersion);
}

void RazorVehicle::destroy() {
    if(currentGameMap->tileExists(location) && isVisible() && RazorMissionRules::wreckBlows(itemID)) {
        RazorMissionRules::blowUpWreck(*this, DeviationReward::liveProvenance(this, getOwner()));
    } else if(currentGameMap->tileExists(location) && isVisible()) {
        Coord realPos(lround(realX), lround(realY));
        const Uint32 explosionID = itemID == Unit_RocketTrike ? static_cast<Uint32>(Explosion_SmallUnit)
            : currentGame->randomGen.getRandOf({Explosion_Medium1, Explosion_Medium2, Explosion_Flames});
        currentGame->getExplosionList().push_back(new Explosion(explosionID, realPos, owner->getHouseID(), itemID));

        if(isVisible(getOwner()->getTeamID()))
            soundPlayer->playSoundAt(itemID == Unit_RocketTrike ? Sound_ExplosionSmall : Sound_ExplosionMedium, location);
    }

    TrackedUnit::destroy();
}

bool RazorVehicle::canAttack(const ObjectBase* object) const {
    // Razor lets the Pitbull and the Stingray fire at aircraft, the Hurricane only at the ground.
    if(object != nullptr && object->isAFlyingUnit()) {
        return hackUnitHitsAircraft(ModManager::instance().getMegaDriveHack(), itemID) && object->getOwner()->getTeamID() != owner->getTeamID()
            && object->isVisible(getOwner()->getTeamID());
    }
    return TrackedUnit::canAttack(object);
}

void RazorVehicle::playAttackSound() {
    soundPlayer->playSoundAt(bulletType == Bullet_SmallRocket ? Sound_RocketSmall : Sound_Rocket, location);
}
