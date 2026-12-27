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

#include <units/Soldier.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <Game.h>
#include <House.h>
#include <SoundPlayer.h>
#include <mod/ModManager.h>

Soldier::Soldier(House* newOwner, int unitType) : InfantryBase(newOwner) {
    Soldier::init(unitType);

    setHealth(getMaxHealth());
}

Soldier::Soldier(InputStream& stream, int unitType) : InfantryBase(stream) {
    Soldier::init(unitType);
}

void Soldier::init(int unitType) {
    itemID = unitType;
    registerUnit();

    numWeapons = 1;
    // Full Version's Sonic Fremen carry the Sonic Tank's weapon.
    const bool sonic = itemID == Unit_GasInfantry && ModManager::instance().getMegaDriveHack() == MegaDriveHack::FullVersion;
    bulletType = sonic ? Bullet_Sonic : Bullet_ShellSmall;

    // In the Razor mod the Soldier is a whole squad.
    const bool squad = itemID == Unit_Infantry
        || (itemID == Unit_Soldier && currentGame->usesRazorUnitRules() && !currentGame->fieldsSquads());
    graphicID = itemID == Unit_GasInfantry ? ObjPic_GasInfantry : squad ? ObjPic_Infantry : ObjPic_Soldier;
    graphic = pGFXManager->getObjPic(graphicID,getOwner()->getHouseID());

    numImagesX = 4;
    numImagesY = squad ? 4 : 3;
}

Soldier::~Soldier() = default;

bool Soldier::canAttack(const ObjectBase* object) const {
    if ((object != nullptr)
        && (object->isAStructure()
            || !object->isAFlyingUnit())
        && ((object->getOwner()->getTeamID() != owner->getTeamID())
            || object->isWildSandworm())
        && object->isVisible(getOwner()->getTeamID()))
    {
        return true;
    }
    else
        return false;
}


void Soldier::playAttackSound() {
    soundPlayer->playSoundAt(bulletType == Bullet_Sonic ? Sound_Sonic : Sound_Gun, location);
}
