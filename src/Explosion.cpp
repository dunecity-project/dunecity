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

#include <Explosion.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <Game.h>
#include <Map.h>
#include <ScreenBorder.h>
#include <misc/MegaDriveGraphics.h>
#include <misc/exceptions.h>
#include <House.h>
#include <mod/ModManager.h>

#define CYCLES_PER_FRAME    5

namespace {

constexpr int FLAME_IMPACT_FIRST_FRAME = 3;
constexpr int FLAME_IMPACT_FADE_FIRST_FRAME = 18;
constexpr int FLAME_IMPACT_LOOP_FRAMES = 3;

}

Explosion::Explosion()
 : explosionID(NONE_ID), house(HOUSE_HARKONNEN)
{
    frameTimer = CYCLES_PER_FRAME;
    currentFrame = 0;
}

Explosion::Explosion(Uint32 explosionID, const Coord& position, int house)
 : explosionID(explosionID), position(position) , house(house)
{
    init();

    frameTimer = CYCLES_PER_FRAME;
    currentFrame = (explosionID == Explosion_FlameImpact || explosionID == Explosion_FlameImpactVisual)
        ? FLAME_IMPACT_FIRST_FRAME
        : 0;
}

Explosion::Explosion(Uint32 explosionID, const Coord& position, int house, Uint32 dyingUnit)
 : Explosion(explosionID, position, house)
{
    if(!GFXManager::usesMegaDriveSprites() || !ModManager::instance().isMegaDriveContentActive()) return;
    switch(dyingUnit) {
        case Unit_Launcher:
        case Unit_Deviator:
        case Unit_Tank:
        case Unit_SonicTank:
        case Unit_SonicTrike:
            this->explosionID = Explosion_MegaDriveMediumUnit;
            break;
        case Unit_EliteSiegeTank:
        case Unit_SiegeTank:
        case Unit_Devastator:
        case Unit_FlameTank:
        case Unit_EliteLauncher:
        case Unit_ChemicalSiegeTank:
            this->explosionID = Explosion_MegaDriveHeavyUnit;
            break;
        default:
            return;
    }
    init();
}
Explosion::Explosion(Uint32 explosionID, const Coord& position, int house, Uint32 damagerID, int persistentDamage, int damageRadius,
                     const DeviationReward::Provenance& provenance)
 : Explosion(explosionID, position, house)
{
    this->damagerID = damagerID;
    this->persistentDamage = persistentDamage;
    this->damageRadius = damageRadius;
    this->provenance = provenance;
}

Explosion::Explosion(InputStream& stream)
{
    explosionID = stream.readUint32();
    position.x = stream.readSint16();
    position.y = stream.readSint16();
    house = stream.readUint32();
    frameTimer = stream.readSint32();
    currentFrame = stream.readSint32();

    init();

    if(currentGame->getLoadedSavegameVersion() >= 9849) {
        // A burning flame keeps hurting after a reload, for the same source, damage, radius
        // and credited house it had before the save.
        damagerID = stream.readUint32();
        persistentDamage = stream.readSint32();
        damageRadius = stream.readSint32();
        provenance.load(stream);
    } else if(explosionID == Explosion_FlameImpact && house >= 0 && house < NUM_HOUSES) {
        // Older saves carry no damage payload at all. Reconstruct a conservative fallback
        // if a game was saved during the very short flame animation; its source stays
        // unknown, so continuing damage earns no outgoing reward.
        provenance.beneficiaryHouse = DeviationReward::Provenance::LegacyUnknownBeneficiary;
        persistentDamage = currentGame->objectData.data[Unit_FlameTank][house].weapondamage / 10;
        if(persistentDamage < 1) {
            persistentDamage = 1;
        }
        damageRadius = TILESIZE;
    }
    if(currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_TORNIE546) {
        extraFireCycles = stream.readSint32();
        fireExtensionGranted = stream.readBool();
        extendingFire = stream.readBool();
        if(extraFireCycles < 0 || extraFireCycles > MILLI2CYCLES(2000)) {
            THROW(std::runtime_error, "Invalid extended flame lifetime");
        }
    }
}

Explosion::~Explosion() = default;

void Explosion::init()
{
    switch(explosionID) {
        case Explosion_Small: {
            graphic = pGFXManager->getObjPic(ObjPic_ExplosionSmall);
            numFrames = 5;
        } break;

        case Explosion_Bomb: {
            // The city airplane's stick bomb: one of the two large building explosions, by the
            // tile it lands on (no random draw: a picture must not move the game's generator),
            // drawn four tiles wide (blitToScreen).
            graphic = pGFXManager->getObjPic((((position.x + position.y) / TILESIZE) & 1) != 0
                                                 ? ObjPic_ExplosionLarge2 : ObjPic_ExplosionLarge1);
            numFrames = 5;
        } break;

        case Explosion_Medium1: {
            graphic = pGFXManager->getObjPic(ObjPic_ExplosionMedium1);
            numFrames = 5;
        } break;

        case Explosion_Medium2: {
            graphic = pGFXManager->getObjPic(ObjPic_ExplosionMedium2);
            numFrames = 5;
        } break;

        case Explosion_Large1: {
            graphic = pGFXManager->getObjPic(ObjPic_ExplosionLarge1);
            numFrames = 5;
        } break;

        case Explosion_Large2: {
            graphic = pGFXManager->getObjPic(ObjPic_ExplosionLarge2);
            numFrames = 5;
        } break;

        case Explosion_Gas: {
            graphic = pGFXManager->getObjPic(ObjPic_Hit_Gas, house);
            numFrames = 5;
        } break;

        case Explosion_ShellSmall: {
            graphic = pGFXManager->getObjPic(ObjPic_Hit_ShellSmall);
            numFrames = 1;
        } break;

        case Explosion_ShellMedium: {
            graphic = pGFXManager->getObjPic(ObjPic_Hit_ShellMedium);
            numFrames = 1;
        } break;

        case Explosion_ShellLarge: {
            graphic = pGFXManager->getObjPic(ObjPic_Hit_ShellLarge);
            numFrames = 1;
        } break;

        case Explosion_MegaDriveMediumUnit:
        case Explosion_MegaDriveHeavyUnit: {
            graphic = pGFXManager->getObjPic(
                explosionID == Explosion_MegaDriveMediumUnit
                    ? ObjPic_MegaDriveMediumUnitDeath : ObjPic_MegaDriveHeavyUnitDeath, house);
            numFrames = 6;
        } break;
        case Explosion_SmallUnit: {
            graphic = pGFXManager->getObjPic(ObjPic_ExplosionSmallUnit);
            numFrames = 2;
        } break;

        case Explosion_Flames: {
            graphic = pGFXManager->getObjPic(ObjPic_ExplosionFlames);
            numFrames = 21;
        } break;

        case Explosion_FlameImpact:
        case Explosion_FlameImpactVisual: {
            // Frames 0-2 contain the burnt vehicle. Flame Tank impacts start
            // at the repeating ground-fire frames and finish with the fade.
            graphic = pGFXManager->getObjPic(ObjPic_ExplosionFlames);
            numFrames = 21;
        } break;

        case Explosion_SpiceBloom: {
            graphic = pGFXManager->getObjPic(ObjPic_ExplosionSpiceBloom);
            numFrames = 3;
        } break;

        default: {
            THROW(std::invalid_argument, "Unknown explosion type %d", explosionID);
        } break;
    }
}

void Explosion::save(OutputStream& stream) const
{
    stream.writeUint32(explosionID);
    stream.writeSint16(position.x);
    stream.writeSint16(position.y);
    stream.writeUint32(house);
    stream.writeSint32(frameTimer);
    stream.writeSint32(currentFrame);
    stream.writeUint32(damagerID);
    stream.writeSint32(persistentDamage);
    stream.writeSint32(damageRadius);
    provenance.save(stream);
    stream.writeSint32(extraFireCycles);
    stream.writeBool(fireExtensionGranted);
    stream.writeBool(extendingFire);
}

void Explosion::blitToScreen() const
{
    SDL_Texture* tex = graphic[currentZoomlevel];
    Uint16 width = static_cast<Uint16>(HighResTextureScale::logicalSizeFor(tex, getWidth(tex) / numFrames, currentZoomlevel));
    Uint16 height = static_cast<Uint16>(HighResTextureScale::logicalSizeFor(tex, getHeight(tex), currentZoomlevel));

    if(screenborder->isInsideScreen(position, Coord(width, height))) {
        SDL_Rect dest = calcSpriteDrawingRect(  graphic[currentZoomlevel],
                                                screenborder->world2screenX(position.x),
                                                screenborder->world2screenY(position.y),
                                                numFrames, 1,
                                                HAlign::Center, VAlign::Center);
        if(explosionID == Explosion_Bomb) {
            // Four tiles wide and high, about the impact point.
            const int side = world2zoomedWorld(4 * TILESIZE);
            dest.x += (dest.w - side) / 2;
            dest.y += (dest.h - side) / 2;
            dest.w = side;
            dest.h = side;
        }
        SDL_Rect source = calcSpriteSourceRect(graphic[currentZoomlevel], currentFrame, numFrames);
        if(GFXManager::isHighResStyle()
           && explosionID != Explosion_SpiceBloom) {
            // Keep fiery blasts crisp and readable without swallowing the hit unit underneath.
            float blastScale = 1.0f;
            if(explosionID == Explosion_Small) {
                blastScale = 0.78f;
            } else if(explosionID == Explosion_Medium1 || explosionID == Explosion_Medium2) {
                blastScale = 0.86f;
            } else if(explosionID == Explosion_Large1 || explosionID == Explosion_Large2) {
                blastScale = 0.90f;
            } else if(explosionID == Explosion_ShellSmall
                      || explosionID == Explosion_ShellMedium
                      || explosionID == Explosion_ShellLarge) {
                blastScale = 0.82f;
            } else if(explosionID == Explosion_SmallUnit) {
                blastScale = 0.85f;
            } else if(explosionID == Explosion_Gas) {
                blastScale = 0.88f;
            }
            if(blastScale != 1.0f) {
                const int newW = static_cast<int>(std::lround(dest.w * blastScale));
                const int newH = static_cast<int>(std::lround(dest.h * blastScale));
                dest.x -= (newW - dest.w) / 2;
                dest.y -= (newH - dest.h) / 2;
                dest.w = newW;
                dest.h = newH;
            }
            // Vary orientation deterministically per blast so simultaneous explosions don't look cloned.
            Uint32 h = static_cast<Uint32>(position.x * 73856093)
                     ^ static_cast<Uint32>(position.y * 19349663)
                     ^ (explosionID * 83492791u);
            h ^= h >> 16;
            const double angle = static_cast<double>(h & 3u) * 90.0;
            const SDL_RendererFlip flip = ((h >> 2) & 1u) ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE;
            SDL_RenderCopyEx(renderer, graphic[currentZoomlevel], &source, &dest, angle, nullptr, flip);
        } else {
            SDL_RenderCopy(renderer, graphic[currentZoomlevel], &source, &dest);
        }
    }
}

void Explosion::update()
{
    if(ModManager::instance().isTornieFamilyContentActive()) {
        if(explosionID == Explosion_FlameImpact && persistentDamage > 0 && !fireExtensionGranted
           && currentFrame < FLAME_IMPACT_FADE_FIRST_FRAME) {
            const auto* owner = currentGame->getHouse(house);
            if(owner && owner->hasRadarSpecialization(HOUSE_KLESHMERSH)) {
                fireExtensionGranted = true;
                extraFireCycles = MILLI2CYCLES(2000);
            }
        }
        if(extendingFire && --extraFireCycles <= 0) {
            extraFireCycles = 0;
            extendingFire = false;
            currentFrame = FLAME_IMPACT_FADE_FIRST_FRAME;
            frameTimer = CYCLES_PER_FRAME + 1;
        }
    }
    frameTimer--;

    if(frameTimer < 0) {
        frameTimer = CYCLES_PER_FRAME;
        currentFrame++;
        if((explosionID == Explosion_MegaDriveMediumUnit || explosionID == Explosion_MegaDriveHeavyUnit)
           && currentFrame == numFrames - 1) frameTimer = MILLI2CYCLES(3000);
        if(ModManager::instance().isTornieFamilyContentActive() && explosionID == Explosion_FlameImpact
           && currentFrame == FLAME_IMPACT_FADE_FIRST_FRAME && extraFireCycles > 0) {
            extendingFire = true;
            currentFrame = FLAME_IMPACT_FADE_FIRST_FRAME - FLAME_IMPACT_LOOP_FRAMES;
        }

        if(explosionID == Explosion_FlameImpact
           && persistentDamage > 0
           && currentFrame >= FLAME_IMPACT_FIRST_FRAME + FLAME_IMPACT_LOOP_FRAMES
           && currentFrame < FLAME_IMPACT_FADE_FIRST_FRAME
           && (currentFrame - FLAME_IMPACT_FIRST_FRAME) % FLAME_IMPACT_LOOP_FRAMES == 0)
        {
            currentGameMap->damage(damagerID, currentGame->getHouse(house), position,
                                   Bullet_Flame, persistentDamage, damageRadius, false, false,
                                   NONE_ID, provenance);
        }

        if(currentFrame >= numFrames) {
            //this explosion is finished
            currentGame->getExplosionList().remove(this);
            delete this;
        }
    }
}
