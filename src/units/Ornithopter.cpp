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

#include <units/Ornithopter.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <Map.h>
#include <House.h>
#include <Game.h>
#include <SoundPlayer.h>
#include <structures/StructureBase.h>
#include <players/QuantBotConfig.h>
#include <players/QuantBot.h>
#include <units/HarvesterHelpers.h>
#include <sand.h>
#include <Definitions.h>
#include <mod/ModManager.h>

#include <iterator>

#define ORNITHOPTER_FRAMETIME 3

namespace {

bool isHumanControlledHouse(const House* house) {
    if(house == nullptr) {
        return false;
    }

    for(const auto& playerPtr : house->getPlayerList()) {
        if(playerPtr && playerPtr->getPlayerclass() == HUMANPLAYERCLASS) {
            return true;
        }
    }

    return false;
}

bool attacksBuildingsOnly() {
    return currentGame != nullptr && currentGame->usesRazorUnitRules();
}

} // namespace

Ornithopter::Ornithopter(House* newOwner, int unitType) : AirUnit(newOwner) {

    Ornithopter::init(unitType);

    setHealth(getMaxHealth());

    timeLastShot = 0;
}

Ornithopter::Ornithopter(InputStream& stream, int unitType) : AirUnit(stream) {
    Ornithopter::init(unitType);

    timeLastShot = stream.readUint32();
}

void Ornithopter::init(int unitType) {
    itemID = unitType;
    registerUnit();

    graphicID = itemID == Unit_EliteOrnithopter ? ObjPic_EliteOrnithopter : ObjPic_Ornithopter;
    graphic = pGFXManager->getObjPic(graphicID,getOwner()->getHouseID());
    shadowGraphicID = GFXManager::usesRazorSheets() && itemID == Unit_EliteOrnithopter
        ? ObjPic_EliteOrnithopterShadow : ObjPic_OrnithopterShadow;
    shadowGraphic = pGFXManager->getObjPic(shadowGraphicID,getOwner()->getHouseID());

    numImagesX = NUM_ANGLES;
    numImagesY = 3;

    numWeapons = 1;
    // Full Version's Ornithopter fires the anti-aircraft rocket and its SU-33 the Launcher's.
    bulletType = ModManager::instance().getMegaDriveHack() != MegaDriveHack::FullVersion ? Bullet_SmallRocket
               : itemID == Unit_EliteOrnithopter ? Bullet_Rocket : Bullet_TurretRocket;

    currentMaxSpeed = currentGame->objectData.data[itemID][getProductionHouseID()].maxspeed;
}

Ornithopter::~Ornithopter() = default;

void Ornithopter::save(OutputStream& stream) const
{
    AirUnit::save(stream);

    stream.writeUint32(timeLastShot);
}

const QuantBot* Ornithopter::autonomousController() const {
    if(owner == nullptr) return nullptr;
    // AI do* helpers bypass human command leases. A human in the same house
    // therefore does not authorize a stale AI order; an actual player order
    // does, including one restored with the existing saved lease.
    for(const auto& player : owner->getPlayerList())
        if(const auto* bot=dynamic_cast<const QuantBot*>(player.get());
            bot && bot->managesAutonomousOrnithopter(this)) return bot;
    return nullptr;
}

bool Ornithopter::isVetoedAutonomousPrey(const ObjectBase* candidate) const {
    if(candidate == nullptr) return false;
    if(!allowsMissionTarget(*candidate)) return true;
    const bool worker = isHarvesterLikeObject(candidate);
    if(worker && !isHumanControlledHouse(owner)) return true;
    const QuantBot* bot = autonomousController();
    if(bot == nullptr) return false;
    if(worker) return true;
    // The difficulty policy is enforced on the hull as well as in the planner
    // and the target searches: a restricted house neither keeps a held order
    // nor fires a shot at something it is not allowed to attack.
    return !bot->authorizesAircraftTarget(this,candidate);
}

void Ornithopter::dropVetoedAutonomousPrey() {
    revalidateMissionTarget();
    if(target && isVetoedAutonomousPrey(target.getObjPointer())) {
        releaseTarget();
    }
}

void Ornithopter::checkPos() {
    dropVetoedAutonomousPrey();
    if(attacksBuildingsOnly()) {
        if(target && !target.getObjPointer()->isAStructure()) {
            releaseTarget();
        }
        if(attackPos.isValid()) {
            attackPos.invalidate();
        }
    }

    AirUnit::checkPos();

    if(!target) {
        if(destination.isValid()) {
            if(blockDistance(location, destination) <= 2) {
                destination.invalidate();
            }
        } else {
            if(blockDistance(location, guardPoint) > 17) {
                setDestination(guardPoint);
            }
        }
    }

    if(currentGame->usesRazorUnitRules()) {
        static constexpr int wings[] = {0, 1, 2, 1};
        drawnFrame = wings[((currentGame->getGameCycleCount() + getObjectID()) / 5) % 4];
    } else {
        drawnFrame = ((currentGame->getGameCycleCount() + getObjectID())/ORNITHOPTER_FRAMETIME) % numImagesY;
    }
}

bool Ornithopter::canAttack(const ObjectBase* object) const {
    if ((object != nullptr) && allowsMissionTarget(*object) && !object->isAFlyingUnit()
        // Mega Drive combat planes (Razor ROM 0x25dc4/0x25dc5, Full Version M3tro) only target buildings.
        && (object->isAStructure() || !attacksBuildingsOnly())
        && ((object->getOwner()->getTeamID() != owner->getTeamID()) || object->isWildSandworm())
        && object->isVisible(getOwner()->getTeamID()))
        return true;
    else
        return false;
}

void Ornithopter::doAttackPos(int xPos, int yPos, bool forced) {
    if(attacksBuildingsOnly()) {
        const Tile* tile = currentGameMap->tileExists(xPos, yPos) ? currentGameMap->getTile(xPos, yPos) : nullptr;
        if(tile != nullptr && tile->hasAStructure()) {
            if(const ObjectBase* building = tile->getGroundObject();
               building != nullptr && building->isAStructure()
               && (tile->isExploredByTeam(owner->getTeamID()) || building->isVisible(owner->getTeamID()))) {
                doAttackObject(building, forced);
            }
        }
        return;
    }
    AirUnit::doAttackPos(xPos, yPos, forced);
    if(ModManager::instance().isTornieFamilyContentActive() && forced
       && isHumanControlledHouse(owner) && currentGameMap->tileExists(xPos, yPos)) {
        setForced(false);
        doSetAttackMode(HUNT);
    }
}

void Ornithopter::doAttackObject(const ObjectBase* object, bool forced) {
    if(object == nullptr || !allowsMissionTarget(*object)) return;
    if(attacksBuildingsOnly() && !object->isAStructure()) return;
    AirUnit::doAttackObject(object, forced);
    if(ModManager::instance().isTornieFamilyContentActive() && forced
       && isHumanControlledHouse(owner) && canAttack(object)) {
        // Keep the selected target forced while closing on it: an unforced
        // Hunt refresh may replace a player's worker target with autonomous prey.
        // releaseTarget() clears forced when that target dies; HUNT then persists.
        doSetAttackMode(HUNT);
    }
}

void Ornithopter::destroy() {
    // place wreck
    if(currentGameMap->tileExists(location)) {
        Tile* pTile = currentGameMap->getTile(location);
        const Uint8 deadType = (itemID == Unit_EliteOrnithopter) ? DeadUnit_EliteOrnithopter : DeadUnit_Ornithopter;
        pTile->assignDeadUnit(deadType, owner->getHouseID(), Coord(lround(realX), lround(realY)));
    }

    AirUnit::destroy();
}

void Ornithopter::playAttackSound() {
    soundPlayer->playSoundAt(Sound_Rocket,location);
}

bool Ornithopter::canPass(int xPos, int yPos) const {
    return (currentGameMap->tileExists(xPos, yPos) && (!currentGameMap->getTile(xPos, yPos)->hasAnAirUnit()));
}



FixPoint Ornithopter::getDestinationAngle() const {
    if(timeLastShot > 0 && (currentGame->getGameCycleCount() - timeLastShot)
           < (currentGame->usesRazorUnitRules() ? MILLI2CYCLES(2000) : MILLI2CYCLES(1000))) {    // an attack every 240 frames in the hack
        // we already shot at target and now want to fly in the opposite direction
        return destinationAngleRad(destination.x*TILESIZE + TILESIZE/2, destination.y*TILESIZE + TILESIZE/2, realX, realY)*8 / (FixPt_PI << 1);
    } else {
        return destinationAngleRad(realX, realY, destination.x*TILESIZE + TILESIZE/2, destination.y*TILESIZE + TILESIZE/2)*8 / (FixPt_PI << 1);
    }
}

bool Ornithopter::attack() {
    revalidateMissionTarget();
    if(attacksBuildingsOnly()) {
        if(target && !target.getObjPointer()->isAStructure()) {
            releaseTarget();
            return false;
        }
        if(!target && attackPos.isValid()) {
            attackPos.invalidate();
            return false;
        }
    }
    // Last line of the worker veto: no shot is fired at a harvester an
    // autonomously flown aircraft should never have been holding, even for the
    // single cycle between acquiring it and the next position update.
    if(target && isVetoedAutonomousPrey(target.getObjPointer())) {
        releaseTarget();
        return false;
    }

    bool bAttacked = AirUnit::attack();

    if(bAttacked) {
        timeLastShot = currentGame->getGameCycleCount();
    }
    return bAttacked;
}

const ObjectBase* Ornithopter::findTarget() const {
    return findTargetForTeam(-1);
}

const ObjectBase* Ornithopter::findTargetForTeam(int team) const {
    if(currentGame->usesRazorUnitRules()) {
        int range = 0;
        switch(getAttackMode()) {
            case HUNT: break;
            case GUARD: case HOLD: range = getWeaponRange(); break;
            case AREAGUARD: range = 10; break;
            case AMBUSH: range = getViewRange(); break;
            default: return nullptr;
        }
        QuantBotMissionAuthority::TargetQueryScope query(*currentGame, *this, team);
        const QuantBot* autonomous = autonomousController();
        const ObjectBase* best = nullptr;
        FixPoint distance = FixPt32_MAX;
        for(const auto* building : structureList) {
            if(!building->isActive() || !allowsMissionTarget(*building, team) || !canAttack(building)
               || !building->isVisible(owner->getTeamID())
               || (autonomous && !autonomous->authorizesAircraftTarget(this, building))) continue;
            const FixPoint candidate = getWeaponDistanceTo(*building);
            if(getAttackMode() != HUNT && candidate > std::max(range, getWeaponRangeAgainst(building))) continue;
            if(candidate < distance) {
                best = building;
                distance = candidate;
            }
        }
        return best;
    }
    const ATTACKMODE mode = getAttackMode();
    if(mode != HUNT || !isHumanControlledHouse(owner)) {
        return ObjectBase::findTargetForTeam(team);
    }

    const QuantBotConfig& config = getQuantBotConfig();
    const int myTeam = owner->getTeamID();
    // Resolved once, not per candidate: this is a whole-list scan already.
    const QuantBot* autonomous = autonomousController();

    const ObjectBase* bestTarget = nullptr;
    double bestScore = -1.0;

    auto evaluateCandidate = [&](const ObjectBase* candidate) {
        if(candidate == nullptr || !allowsMissionTarget(*candidate, team) || !candidate->isActive()) {
            return;
        }

        // Autonomous acquisition never picks a worker, matching the veto the
        // shared searches in ObjectBase::findTarget() apply to this hull, and
        // obeys the difficulty policy when a bot is flying this hull.
        if(isHarvesterLikeObject(candidate)) {
            return;
        }

        if(autonomous != nullptr && !autonomous->authorizesAircraftTarget(this,candidate)) {
            return;
        }

        const House* candidateOwner = candidate->getOwner();
        if(candidateOwner == nullptr || candidateOwner->getTeamID() == myTeam) {
            return;
        }

        if(!candidate->isVisible(myTeam) || !canAttack(candidate)) {
            return;
        }

        const auto& priority = candidate->isAStructure()
            ? config.getStructurePriority(candidate->getItemID())
            : config.getUnitPriority(candidate->getItemID());
        const int weight = priority.build + priority.target;
        if(weight <= 0) {
            return;
        }

        FixPoint dist = blockDistance(getLocation(), candidate->getLocation());
        const double score = static_cast<double>(weight) / (dist.toDouble() + 1.0);

        if(score > bestScore) {
            bestScore = score;
            bestTarget = candidate;
        }
    };

    for(const StructureBase* pStructure : structureList) {
        evaluateCandidate(pStructure);
    }

    for(const UnitBase* pUnit : unitList) {
        evaluateCandidate(pUnit);
    }

    if(bestTarget != nullptr) {
        return bestTarget;
    }

    return ObjectBase::findTargetForTeam(team);
}
