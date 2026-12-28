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

#include <units/Frigate.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <FileClasses/SFXManager.h>
#include <House.h>
#include <Map.h>
#include <Game.h>
#include <SoundPlayer.h>

#include <structures/StarPort.h>

#include <misc/MegaDriveGraphics.h>

#include <algorithm>
#include <cmath>

Frigate::Frigate(House* newOwner) : AirUnit(newOwner)
{
    Frigate::init();

    setHealth(getMaxHealth());

    attackMode = GUARD;

    respondable = false;
    droppedOffCargo = false;
}

Frigate::Frigate(InputStream& stream) : AirUnit(stream)
{
    Frigate::init();

    droppedOffCargo = stream.readBool();
}

void Frigate::init()
{
    itemID = Unit_Frigate;
    registerUnit();

    canAttackStuff = false;

    graphicID = ObjPic_Frigate;
    graphic = pGFXManager->getObjPic(graphicID,getOwner()->getHouseID());
    shadowGraphicID = ObjPic_FrigateShadow;
    shadowGraphic = pGFXManager->getObjPic(shadowGraphicID,getOwner()->getHouseID());

    numImagesX = NUM_ANGLES;
    numImagesY = 1;
}

Frigate::~Frigate()
{
    StarPort* pStarPort = dynamic_cast<StarPort*>(target.getObjPointer());
    if(pStarPort && !droppedOffCargo) {
        pStarPort->informFrigateDestroyed();
    }
}

void Frigate::save(OutputStream& stream) const
{
    AirUnit::save(stream);

    stream.writeBool(droppedOffCargo);
}

bool Frigate::canPass(int xPos, int yPos) const
{
    // frigate can always pass other air units
    return currentGameMap->tileExists(xPos, yPos);
}

bool Frigate::isUnloading() const
{
    if(!droppedOffCargo) return false;
    const auto* pStarPort = dynamic_cast<const StarPort*>(target.getStructurePointer());
    return pStarPort != nullptr && pStarPort->isDeploying();
}

void Frigate::blitToScreen()
{
    if(GFXManager::activeGraphicsStyle() != GRAPHICS_STYLE_HIGHRES) {
        AirUnit::blitToScreen();
        return;
    }

    // The frigate flies to a tile of the Starport, but the landing pad is its lower left 2x2 tiles.
    // Ease the picture onto the centre of the pad, and bring the shadow in as it comes down.
    if(const auto* pStarPort = target.getStructurePointer();
       pStarPort != nullptr && pStarPort->getItemID() == Structure_StarPort && destination.isValid()) {
        drawnDock = destination * TILESIZE + Coord(TILESIZE/2, TILESIZE/2);
        drawnPadOffset = pStarPort->getLocation() * TILESIZE + Coord(TILESIZE, 2*TILESIZE) - drawnDock;
    }

    double landed = 0.0;
    if(drawnDock.isValid()) {
        const double distance = std::hypot(realX.toDouble() - drawnDock.x, realY.toDouble() - drawnDock.y);
        landed = std::clamp(1.0 - distance / (4.0*TILESIZE), 0.0, 1.0);
        landed = landed * landed * (3.0 - 2.0*landed);
    }

    drawAircraft(realX + static_cast<int>(std::lround(drawnPadOffset.x * landed)),
                 realY + static_cast<int>(std::lround(drawnPadOffset.y * landed)),
                 4 - static_cast<int>(std::lround(2.0*landed)),
                 12 - static_cast<int>(std::lround(9.0*landed)));
}

void Frigate::checkPos()
{
    AirUnit::checkPos();

    if ((location == destination) && (distanceFrom(realX, realY, destination.x * TILESIZE + (TILESIZE/2), destination.y * TILESIZE + (TILESIZE/2)) < TILESIZE/8) ) {
        StarPort* pStarport = dynamic_cast<StarPort*>(target.getStructurePointer());

        if(pStarport != nullptr && !droppedOffCargo) {
            pStarport->startDeploying();
            droppedOffCargo = true;
            if(currentGame->usesRazorUnitRules()) {
                // The hack's Frigate touches down and leaves at once.
                setTarget(nullptr);
                setDestination(guardPoint);
            }
            soundPlayer->playSoundAt(Sound_Drop, location);
        }
    }
}

bool Frigate::update() {
    const bool unloading = isUnloading();
    if(droppedOffCargo && !unloading && destination != guardPoint) {
        // The last unit is out, or the Starport is gone: take off.
        setTarget(nullptr);
        setDestination(guardPoint);
    }

    const FixPoint& maxSpeed = currentGame->objectData.data[itemID][getProductionHouseID()].maxspeed;

    FixPoint dist = -1;
    ObjectBase* pTarget = target.getObjPointer();
    if(pTarget != nullptr && pTarget->isAUnit()) {
        dist = distanceFrom(realX, realY, pTarget->getRealX(), pTarget->getRealY());
    } else if((pTarget != nullptr) || !droppedOffCargo) {
        dist = distanceFrom(realX, realY, destination.x*TILESIZE + TILESIZE/2, destination.y*TILESIZE + TILESIZE/2);
    }

    if(unloading) {
        currentMaxSpeed = 0;
    } else if(currentGame->usesRazorUnitRules()) {
        // The hack's Frigate brakes from nine tiles out, in proportion to what is left, and leaves a little slower
        // than it came (ROM, measured: 0.135 tiles a frame in, 0.0147 of the distance a frame when braking, 0.124 out).
        if(dist >= 0) currentMaxSpeed = std::min(dist, std::clamp(dist*maxSpeed/(TILESIZE*9), 0.5_fix, maxSpeed));
        else currentMaxSpeed = std::min(currentMaxSpeed + 0.2_fix, maxSpeed*0.92_fix);
    } else if(dist >= 0) {
        static const FixPoint minSpeed = FixPoint32(TILESIZE/32);
        if(dist < TILESIZE/2) {
            currentMaxSpeed = std::min(dist, minSpeed);
        } else if(dist >= 10*TILESIZE) {
            currentMaxSpeed = maxSpeed;
        } else {
            FixPoint m = (maxSpeed-minSpeed) / ((10*TILESIZE)-(TILESIZE/2));
            FixPoint t = minSpeed-(TILESIZE/2)*m;
            currentMaxSpeed = dist*m+t;
        }
    } else {
        currentMaxSpeed = std::min(currentMaxSpeed + 0.2_fix, maxSpeed);
    }

    if(AirUnit::update() == false) {
        return false;
    }

    // check if target is destroyed
    if((droppedOffCargo == false) && target.getStructurePointer() == nullptr) {
        setDestination(guardPoint);
        droppedOffCargo = true;
    }

    // check if this frigate has to be removed because it has just brought all units to the Starport
    if (active) {
        if(droppedOffCargo
            && ((getRealX() < -TILESIZE) || (getRealX() > (currentGameMap->getSizeX()+1)*TILESIZE)
                || (getRealY() < -TILESIZE) || (getRealY() > (currentGameMap->getSizeY()+1)*TILESIZE))) {

            setVisible(VIS_ALL, false);
            destroy();
            return false;
        }
    }
    return true;
}

void Frigate::deploy(const Coord& newLocation) {
    AirUnit::deploy(newLocation);

    respondable = false;
}

void Frigate::turn() {
    if(isUnloading()) return;

    if (active && droppedOffCargo
        && ((getRealX() < TILESIZE/2) || (getRealX() > currentGameMap->getSizeX()*TILESIZE - TILESIZE/2)
            || (getRealY() < TILESIZE/2) || (getRealY() > currentGameMap->getSizeY()*TILESIZE - TILESIZE/2))) {
        // already partially outside the map => do not turn
        return;
    }

    AirUnit::turn();
}
