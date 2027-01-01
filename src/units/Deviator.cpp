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

#include <units/Deviator.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <misc/MegaDriveGraphics.h>
#include <misc/RazorMissionRules.h>
#include <House.h>
#include <Game.h>
#include <Map.h>
#include <Explosion.h>
#include <ScreenBorder.h>
#include <SoundPlayer.h>
#include <mod/ModManager.h>

Deviator::Deviator(House* newOwner) : TrackedUnit(newOwner)
{
    Deviator::init();

    setHealth(getMaxHealth());
}

Deviator::Deviator(InputStream& stream) : TrackedUnit(stream)
{
    Deviator::init();
}

void Deviator::init()
{
    itemID = Unit_Deviator;
    registerUnit();

    usesFullSprite = false;
    graphicID = ObjPic_Tank_Base;
    const bool tornieActive = ModManager::instance().isInitialized()
        && ModManager::instance().isTornieFamilyContentActive();
    gunGraphicID = tornieActive || ModManager::instance().isMegaDriveContentActive() ? ObjPic_DeviatorGunTornie : ObjPic_Launcher_Gun;
    graphic = pGFXManager->getObjPic(graphicID,getOwner()->getHouseID());
    turretGraphic = pGFXManager->getObjPic(gunGraphicID, tornieActive ? HOUSE_HARKONNEN : getOwner()->getHouseID());

    numImagesX = NUM_ANGLES;
    numImagesY = 1;

    numWeapons = 1;
    bulletType = Bullet_DRocket;
}

Deviator::~Deviator() = default;

void Deviator::refreshGraphics() {
    TrackedUnit::refreshGraphics();
    if(owner != nullptr && gunGraphicID >= 0 && pGFXManager != nullptr) {
        const bool tornieActive = ModManager::instance().isInitialized()
            && ModManager::instance().isTornieFamilyContentActive();
        turretGraphic = pGFXManager->getObjPic(gunGraphicID, tornieActive ? HOUSE_HARKONNEN : owner->getHouseID());
    }
}

void Deviator::blitToScreen()
{
    // The Mega Drive sheets have the whole vehicle; the Tornie mods keep their own launcher on the tank's hull.
    if(GFXManager::usesRazorSheets() || (GFXManager::usesMegaDriveSprites() && gunGraphicID == ObjPic_Launcher_Gun)) {
        blitWholeVehicle(turretGraphic[currentZoomlevel]);
        return;
    }
    int x1 = screenborder->world2screenX(realX);
    int y1 = screenborder->world2screenY(realY);

    SDL_Texture* pUnitGraphic = graphic[currentZoomlevel];
    SDL_Rect source1 = calcSpriteSourceRect(pUnitGraphic, drawnAngle, numImagesX);
    SDL_Rect dest1 = calcSpriteDrawingRect( pUnitGraphic, x1, y1, numImagesX, 1, HAlign::Center, VAlign::Center);

    SDL_RenderCopy(renderer, pUnitGraphic, &source1, &dest1);

    if(usesFullSprite) {
        if(isBadlyDamaged()) {
            drawSmoke(x1, y1);
        }
        return;
    }

    const Coord deviatorTurretOffset[] =    {   Coord(0, -12),
                                                Coord(0, -8),
                                                Coord(0, -8),
                                                Coord(0, -8),
                                                Coord(0, -12),
                                                Coord(0, -8),
                                                Coord(0, -8),
                                                Coord(0, -8)
                                            };

    SDL_Texture* pTurretGraphic = turretGraphic[currentZoomlevel];
    SDL_Rect source2 = calcSpriteSourceRect(pTurretGraphic, drawnAngle, numImagesX);
    const bool highRes = GFXManager::activeGraphicsStyle() == GRAPHICS_STYLE_HIGHRES;
    SDL_Rect dest2 = calcSpriteDrawingRect( pTurretGraphic,
                                            highRes ? x1 : screenborder->world2screenX(realX + deviatorTurretOffset[drawnAngle].x),
                                            highRes ? y1 : screenborder->world2screenY(realY + deviatorTurretOffset[drawnAngle].y),
                                            numImagesX, 1, HAlign::Center, VAlign::Center);

    SDL_RenderCopy(renderer, pTurretGraphic, &source2, &dest2);

    if(isBadlyDamaged()) {
        drawSmoke(x1, y1);
    }
}

void Deviator::destroy() {
    if(currentGameMap->tileExists(location) && isVisible()) {
        Coord realPos(lround(realX), lround(realY));
        Uint32 explosionID = currentGame->randomGen.getRandOf({Explosion_Medium1, Explosion_Medium2,Explosion_Flames});
        currentGame->getExplosionList().push_back(new Explosion(explosionID, realPos, owner->getHouseID(), itemID));

        if(isVisible(getOwner()->getTeamID()))
            soundPlayer->playSoundAt(Sound_ExplosionMedium,location);
    }

    TrackedUnit::destroy();
}

bool Deviator::canAttack(const ObjectBase* object) const
{
    // Gas converts crews, so aircraft with a crew are valid targets too:
    // Ornithopters and Carryalls both convert on impact. The rule is
    // shared with the gas impact in Map::damage, so the weapon never selects a
    // target the gas cannot actually convert.
    if ((object != nullptr) && !object->isAStructure()
        && RazorMissionRules::gasCanConvert(*static_cast<const UnitBase*>(object))
        && (object->getOwner()->getTeamID() != owner->getTeamID())
        && object->isVisible(getOwner()->getTeamID()))
        return true;
    else
        return false;
}

void Deviator::playAttackSound() {
    soundPlayer->playSoundAt(Sound_Rocket,location);
}
