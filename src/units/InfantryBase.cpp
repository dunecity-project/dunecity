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

#include <units/InfantryBase.h>
#include <Achievements/AchievementEvents.h>

#include <globals.h>

#include <House.h>
#include <Game.h>
#include <Map.h>
#include <SpatialGrid.h>
#include <SoundPlayer.h>
#include <ScreenBorder.h>
#include <FileClasses/GFXManager.h>
#include <misc/MegaDriveGraphics.h>
#include <mod/ModManager.h>

#include <players/HumanPlayer.h>
#include <players/QuantBotMissionAuthority.h>

#include <structures/StructureBase.h>
#include <structures/Refinery.h>
#include <structures/RepairYard.h>
#include <structures/WindTrap.h>
#include <structures/ZoneStructure.h>
#include <dunecity/ZoneGarrisonPolicy.h>
#include <units/Harvester.h>
#include <units/HarvesterHelpers.h>
#include <units/TrackedUnit.h>
#include <algorithm>
#include <array>
#include <cmath>

// the position on the tile
Coord tilePositionOffset[5] = { Coord(0,0), Coord(-TILESIZE/4,-TILESIZE/4), Coord(TILESIZE/4,-TILESIZE/4), Coord(-TILESIZE/4,TILESIZE/4), Coord(TILESIZE/4,TILESIZE/4)};

namespace {
/// An infantry sub-position's offset from its tile centre. INVALID_POS (not placed) is the centre, and
/// so is a value past the table, which only a save written before Tile::assignInfantry kept positions
/// on the tile can hold: reading past the table took a pointer stored after it, a different
/// realX/realY in every process (ASLR), so the same seed played differently on each host.
Coord subTileOffset(int position) {
    return (position >= 0 && position < NUM_INFANTRY_PER_TILE) ? tilePositionOffset[position] : Coord(0, 0);
}
}


InfantryBase::InfantryBase(House* newOwner) : GroundUnit(newOwner) {

    InfantryBase::init();

    setHealth(getMaxHealth());

    tilePosition = INVALID_POS;
    oldTilePosition = INVALID_POS;
}

InfantryBase::InfantryBase(InputStream& stream) : GroundUnit(stream) {

    InfantryBase::init();

    tilePosition = stream.readSint8();
    oldTilePosition = stream.readSint8();
}

void InfantryBase::init() {
    infantry = true;
    walkFrame = 0;
}

InfantryBase::~InfantryBase() = default;

const ObjectBase* InfantryBase::findTarget() const {
    return findTargetForTeam(-1);
}

const ObjectBase* InfantryBase::findTargetForTeam(int team) const {
    if((!ModManager::instance().isTornieFamilyContentActive() && !currentGame->usesRazorUnitRules())
       || attackMode != SABOTAGE || !canCaptureStructures()) return GroundUnit::findTargetForTeam(team);
    const StructureBase* closest = nullptr;
    FixPoint distance = FixPt_MAX;
    for(const auto* structure : structureList) {
        if(!allowsMissionTarget(*structure, team) || !structure->isActive() || !structure->canBeCaptured()
           || structure->getOwner()->getTeamID() == owner->getTeamID()
           || !structure->isVisible(owner->getTeamID())) continue;
        const FixPoint candidateDistance = blockDistance(location, structure->getClosestPoint(location));
        if(candidateDistance < distance || (candidateDistance == distance
           && closest && structure->getObjectID() < closest->getObjectID())) {
            closest = structure;
            distance = candidateDistance;
        }
    }
    return closest;
}

void InfantryBase::targeting() {
    revalidateMissionTarget();
    if(garrisonRelocationTarget_ != NONE_ID) {
        const auto* zone = dynamic_cast<const ZoneStructure*>(target.getObjPointer());
        if(!ZoneStructure::garrisonsEnabled() || zone == nullptr
           || zone->getObjectID() != garrisonRelocationTarget_ || attackMode != CAPTURE
           || !zone->mayEnterGarrison(this)) {
            // A lost/hostile shelter cancels an automatic transfer, never turns it into assault.
            setTarget(nullptr);
            setForced(false);
            doSetAttackMode(GUARD);
            return;
        }
    }
    if(bFollow && ZoneStructure::garrisonsEnabled()) {
        const auto* zone = dynamic_cast<const ZoneStructure*>(target.getObjPointer());
        if(zone && zone->getOwner()->getTeamID() != owner->getTeamID()) {
            if(attackMode == CAPTURE) {
                // Own-zone capture orders use Follow too. Preserve their explicit intent
                // when the target changes hands; live occupancy still decides whether it can be taken.
                bFollow = false;
                targetFriendly = false;
                setForced(true);
                clearPath();
            } else {
                setTarget(nullptr);
                setForced(false);
                doSetAttackMode(GUARD);
                return;
            }
        }
    }
    if((!ModManager::instance().isTornieFamilyContentActive() && !currentGame->usesRazorUnitRules())
       || attackMode != SABOTAGE || !canCaptureStructures()) {
        GroundUnit::targeting();
        return;
    }
    const bool hadTarget = target.getObjectID() != NONE_ID;
    const auto* structure = dynamic_cast<const StructureBase*>(target.getObjPointer());
    if(!structure || !structure->isActive() || !structure->canBeCaptured()
       || structure->getOwner()->getTeamID() == owner->getTeamID()
       || !structure->isVisible(owner->getTeamID())) {
        if(hadTarget) releaseTarget();
        if(findTargetTimer == 0) enqueueTargetRequest(TargetRequestKind::Acquire);
    }
    engageTarget();
}


void InfantryBase::save(OutputStream& stream) const {

    GroundUnit::save(stream);

    stream.writeSint8(tilePosition);
    stream.writeSint8(oldTilePosition);
}

void InfantryBase::handleCaptureClick(int xPos, int yPos) {
    if(respondable && canCaptureStructures()
       && (!currentGame->isCitySimEnabled() || ZoneStructure::garrisonsEnabled())) {
        if (currentGameMap->tileExists(xPos, yPos)) {
            if (currentGameMap->getTile(xPos,yPos)->hasAnObject()) {
                // capture structure
                ObjectBase* tempTarget = currentGameMap->getTile(xPos,yPos)->getObject();

                currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_INFANTRY_CAPTURE,objectID,tempTarget->getObjectID()));
            }
        }
    }

}

void InfantryBase::doCaptureStructure(Uint32 targetStructureID) {
    const StructureBase* pStructure = dynamic_cast<StructureBase*>(currentGame->getObjectManager().getObject(targetStructureID));
    doCaptureStructure(pStructure);
}

void InfantryBase::doCaptureStructure(const StructureBase* pStructure) {
    if(pStructure == nullptr || !allowsMissionTarget(*pStructure)) return;
    garrisonRelocationTarget_ = NONE_ID;
    // Capture never assaults an occupied zone, even if damage or a different entry point
    // would otherwise permit the order. The player must clear it with an actual Attack.
    const auto* zone = dynamic_cast<const ZoneStructure*>(pStructure);
    if(zone != nullptr && zone->heldAgainst(this)) {
        SDL_Log("ZONE_GARRISON: event=refused_at_order house=%d unit=%u item=%d zone=%u occupants=%d health=%d max_health=%d why=held_by_other cycle=%u",
                owner->getHouseID(), objectID, itemID, zone->getObjectID(), zone->getGarrisonSize(),
                zone->getHealth().lround(), zone->getMaxHealth(), currentGame->getGameCycleCount());
        return;
    }
    if(zone != nullptr && currentGame->isCitySimEnabled()) {
        if(!ZoneStructure::garrisonsEnabled() || !canCaptureStructures()) return;
        const bool own = zone->getOwner()->getTeamID() == getOwner()->getTeamID();
        if(own && !zone->mayEnterGarrison(this)) {
            SDL_Log("ZONE_GARRISON: event=refused_at_order house=%d unit=%u item=%d zone=%u occupants=%d health=%d max_health=%d cycle=%u",
                    owner->getHouseID(), objectID, itemID, zone->getObjectID(), zone->getGarrisonSize(),
                    zone->getHealth().lround(), zone->getMaxHealth(), currentGame->getGameCycleCount());
            return;
        }
        // A soldier already beside the zone walks straight in.
        if(!moving && location.isValid()
           && blockDistance(location, zone->getClosestPoint(location)) <= DuneCity::ZoneGarrison::kEntryDistance
           && (const_cast<ZoneStructure*>(zone)->captureWithoutGarrison(this)
               || const_cast<ZoneStructure*>(zone)->enterGarrison(this))) {
            currentGame->getQuantBotMissionAuthority().accepted(*currentGame, *this);
            return;
        }
        if(own) doMove2Object(zone);
        else doAttackObject(zone, true);
        doSetAttackMode(CAPTURE);
        currentGame->getQuantBotMissionAuthority().accepted(*currentGame, *this);
        return;
    }

    if((ModManager::instance().isTornieFamilyContentActive() && !canCaptureStructures())
       || (pStructure == nullptr) || (pStructure->canBeCaptured() == false)
       || (pStructure->getOwner()->getTeamID() == getOwner()->getTeamID())) {
        // does not exist anymore, cannot be captured or is a friendly building
        return;
    }

    doAttackObject(pStructure, true);
    doSetAttackMode(CAPTURE);
    currentGame->getQuantBotMissionAuthority().accepted(*currentGame, *this);
}

void InfantryBase::assignToMap(const Coord& pos) {
    if(currentGameMap->tileExists(pos)) {
        oldTilePosition = tilePosition;
        tilePosition = currentGameMap->getTile(pos)->assignInfantry(getObjectID());
        currentGameMap->viewMap(owner->getHouseID(), pos, getViewRange());
    }
}

namespace {

int angleToInfantryCol(int a) {
    if(a == UP) return 1;
    if(a == DOWN) return 3;
    if(a == LEFTUP || a == LEFTDOWN || a == LEFT) return 2;
    return 0; // RIGHT
}

/// Pure deterministic C&C-style idle fidget for a single infantryman (or one member of a High Res squad):
/// stands naturally on both feet (row 1), periodically looks around, and occasionally takes a couple of
/// short steps (2..3.5 world px) within its tile using walk frames before settling back into standing stance.
void computeInfantryMemberPose(Uint32 objectID, int memberIdx, Uint32 cycle,
                               int baseAngle, int walkFrame, bool isMoving, bool isIdle,
                               int numRows, int& outCol, int& outRow, double& outDx, double& outDy) {
    static constexpr int kWalk3[4] = { 0, 1, 2, 1 };
    const int baseCol = angleToInfantryCol(baseAngle);
    outCol = baseCol;
    outDx = 0.0;
    outDy = 0.0;

    if(isMoving) {
        const int phase = (walkFrame + memberIdx * 13) % 40;
        const int step = phase / 10;
        outRow = (numRows == 3) ? kWalk3[step] : (step % numRows);
        return;
    }

    // Standing at attention / combat stance: row 1 is feet-planted standing on 3-row sheets (rows 0 & 2 are mid-stride).
    outRow = (numRows == 3) ? 1 : 0;
    if(!isIdle || numRows != 3) {
        return;
    }

    const Uint32 seed = UnitBase::idleFidgetHash(objectID, static_cast<Uint32>(memberIdx * 7919 + 17));
    const Uint32 period = 190u + (seed % 150u); // ~3.2..5.6 seconds per posture/step window
    const Uint32 shifted = cycle + (seed >> 6);
    const Uint32 epoch = shifted / period;
    const Uint32 phase = shifted % period;

    auto spotForEpoch = [&](Uint32 ep, double& sx, double& sy) {
        const Uint32 hs = UnitBase::idleFidgetHash(objectID, static_cast<Uint32>(memberIdx * 1009) ^ (ep * 2654435761u));
        // Hold still on ~55% of epochs by repeating the previous epoch's spot.
        const Uint32 effectiveEp = (ep > 0 && (hs % 100u) >= 45u) ? (ep - 1u) : ep;
        const Uint32 hp = UnitBase::idleFidgetHash(objectID, static_cast<Uint32>(memberIdx * 4099) ^ (effectiveEp * 2246822519u));
        const double ang = static_cast<double>(hp & 255u) * (6.28318530718 / 256.0);
        const double rad = 3.0 + static_cast<double>((hp >> 8) & 15u) * (5.5 / 15.0);
        sx = std::cos(ang) * rad;
        sy = std::sin(ang) * rad;
    };

    double prevX = 0.0, prevY = 0.0, curX = 0.0, curY = 0.0;
    spotForEpoch(epoch > 0 ? epoch - 1u : 0u, prevX, prevY);
    spotForEpoch(epoch, curX, curY);

    const double moveDx = curX - prevX;
    const double moveDy = curY - prevY;
    const double moveDist = std::hypot(moveDx, moveDy);
    constexpr Uint32 kStepCycles = 42u;

    if(moveDist > 1.5 && phase < kStepCycles) {
        const double t = static_cast<double>(phase) / static_cast<double>(kStepCycles);
        const double smooth = t * t * (3.0 - 2.0 * t);
        outDx = prevX + moveDx * smooth;
        outDy = prevY + moveDy * smooth;
        // Face direction of the short step while walking
        if(std::abs(moveDx) >= std::abs(moveDy)) {
            outCol = (moveDx >= 0.0) ? 0 : 2;
        } else {
            outCol = (moveDy >= 0.0) ? 3 : 1;
        }
        outRow = kWalk3[(phase / 9u) & 3u];
    } else {
        outDx = curX;
        outDy = curY;
        outRow = 1; // planted standing stance
        // Natural C&C look-around: keep loosely near squad facing, occasionally glancing to flank or rear
        const Uint32 hl = UnitBase::idleFidgetHash(objectID, static_cast<Uint32>(memberIdx * 3137) ^ (epoch * 0x9E3779B9u));
        const Uint32 lookRoll = hl % 100u;
        if(lookRoll < 40u) {
            outCol = baseCol;
        } else if(lookRoll < 78u) {
            outCol = (baseCol + (((hl >> 8) & 1u) ? 1 : 3)) & 3;
        } else {
            outCol = (hl >> 10) & 3;
        }
    }
}

} // namespace

void InfantryBase::blitToScreen() {
    const bool isMovingNow = moving && !justStoppedMoving;
    const bool isIdle = canIdleFidget();
    const Uint32 cycle = currentGame != nullptr ? currentGame->getGameCycleCount() : 0u;

    // In High Res mode, draw 3-man squads as three individual articulated soldiers from ObjPic_Trooper /
    // ObjPic_Soldier so each man stands naturally on both feet, sits in a slightly varied organic cluster,
    // and fidgets/looks around/paces like Command & Conquer infantry instead of a frozen mid-stride clone.
    if(GFXManager::activeGraphicsStyle() == GRAPHICS_STYLE_HIGHRES
       && (graphicID == ObjPic_Troopers || graphicID == ObjPic_Infantry)
       && owner != nullptr) {
        const unsigned int singleID = (graphicID == ObjPic_Troopers) ? ObjPic_Trooper : ObjPic_Soldier;
        SDL_Texture* singleTex = pGFXManager->getZoomedObjPic(singleID, owner->getHouseID(), currentZoomlevel);
        if(singleTex != nullptr) {
            struct SquadMemberDraw {
                double wx, wy;
                int col, row;
            };
            // Organic per-squad loose triangle (varied angle & slight spacing jitter by objectID)
            const Uint32 fHash = UnitBase::idleFidgetHash(objectID, 0x7331u);
            const double baseRot = static_cast<double>(fHash & 63u) * (6.28318530718 / 64.0);
            std::array<SquadMemberDraw, 3> members{};
            for(int m = 0; m < 3; ++m) {
                const Uint32 mh = UnitBase::idleFidgetHash(objectID, static_cast<Uint32>(m * 541 + 91));
                const double theta = baseRot + m * 2.09439510239 + (static_cast<double>(mh & 31u) / 31.0 - 0.5) * 0.45;
                const double rad = 14.5 + static_cast<double>((mh >> 6) & 15u) * (4.5 / 15.0);
                double dx = 0.0, dy = 0.0;
                int col = 0, row = 1;
                computeInfantryMemberPose(objectID, m, cycle, drawnAngle, walkFrame, isMovingNow, isIdle,
                                          3, col, row, dx, dy);
                members[m] = { realX.toDouble() + std::cos(theta) * rad + dx,
                               realY.toDouble() + std::sin(theta) * rad + dy,
                               col, row };
            }
            // Depth-sort back-to-front by Y so nearer soldiers cleanly overlap behind soldiers
            std::sort(members.begin(), members.end(),
                      [](const SquadMemberDraw& a, const SquadMemberDraw& b) { return a.wy < b.wy; });

            for(const auto& m : members) {
                const int sx = screenborder->world2screenX(static_cast<float>(m.wx));
                const int sy = screenborder->world2screenY(static_cast<float>(m.wy));
                SDL_Rect source = calcSpriteSourceRect(singleTex, m.col, 4, m.row, 3);
                SDL_Rect dest = calcSpriteDrawingRect(singleTex, sx, sy, 4, 3, HAlign::Center, VAlign::Center);
                // Scale individual men to ~85% of single-soldier size so 3 men read cleanly inside one 64-unit tile
                const int scaledW = std::max(1, static_cast<int>(std::lround(dest.w * 0.85)));
                const int scaledH = std::max(1, static_cast<int>(std::lround(dest.h * 0.85)));
                dest.x = sx - scaledW / 2;
                dest.y = sy - scaledH / 2;
                dest.w = scaledW;
                dest.h = scaledH;
                SDL_RenderCopy(renderer, singleTex, &source, &dest);
            }
            return;
        }
    }

    int temp = angleToInfantryCol(drawnAngle);
    int row = (walkFrame/10 == 3 && numImagesY < 4) ? 1 : walkFrame/10;
    double fidgetDx = 0.0, fidgetDy = 0.0;
    if(numImagesY == 3) {
        computeInfantryMemberPose(objectID, 0, cycle, drawnAngle, walkFrame, isMovingNow, isIdle,
                                  3, temp, row, fidgetDx, fidgetDy);
    }

    const int drawX = screenborder->world2screenX(static_cast<float>(realX.toDouble() + fidgetDx));
    const int drawY = screenborder->world2screenY(static_cast<float>(realY.toDouble() + fidgetDy));
    SDL_Rect dest = calcSpriteDrawingRect(  graphic[currentZoomlevel],
                                            drawX, drawY,
                                            numImagesX, numImagesY,
                                            HAlign::Center, VAlign::Center);

    SDL_Rect source = calcSpriteSourceRect(graphic[currentZoomlevel], temp, numImagesX, row, numImagesY);

    const bool enhancedInfantry = getItemID() == Unit_Soldier
        && owner->getHouseID() == HOUSE_HARKONNEN
        && pGFXManager->isDune2RGraphicsActive();
    const Uint8 blend = enhancedInfantry ? pGFXManager->getDune2RVisualBlend() : 0;
    const bool classicAlreadyDrawn = blend > 0 && blend < SDL_ALPHA_OPAQUE;
    if(classicAlreadyDrawn) {
        SDL_RenderCopy(renderer, graphic[currentZoomlevel], &source, &dest);
    }
    if(blend > 0 && drawEnhancedUnitSprite(drawX, drawY)) {
        return;
    }
    if(classicAlreadyDrawn) {
        return;
    }
    SDL_RenderCopy(renderer, graphic[currentZoomlevel], &source, &dest);
}

bool InfantryBase::canPass(int xPos, int yPos) const {
    bool passable = false;
    if(currentGameMap->tileExists(xPos, yPos)) {
        Tile* pTile = currentGameMap->getTile(xPos, yPos);
        if(!pTile->hasAGroundObject()) {
            if(pTile->getType() != Terrain_Mountain) {
                passable = true;
            } else {
                /* if this unit is infantry so can climb, and tile can take more infantry */
                if(pTile->infantryNotFull()) {
                    passable = true;
                }
            }
        } else {
            ObjectBase *object = pTile->getGroundObject();

            if((object != nullptr) && (object->getObjectID() == target.getObjectID())
                && object->isAStructure()
                && (object->getOwner()->getTeamID() != owner->getTeamID()
                    || (currentGame->usesRazorUnitRules() && goingToRepairYard
                        && object->getItemID() == Structure_RepairYard && object->getOwner() == owner))
                && object->isVisible(getOwner()->getTeamID())
                && !(canCaptureStructures() && ZoneStructure::garrisonsEnabled()
                     && dynamic_cast<const ZoneStructure*>(object))) {
                passable = true;
            } else {
                passable = (!pTile->hasANonInfantryGroundObject()
                            && (pTile->infantryNotFull()
                            && (pTile->getInfantryTeam() == getOwner()->getTeamID())));
            }
        }
    }
    return passable;
}

void InfantryBase::checkPos() {
    revalidateMissionTarget();
    if(currentGame->usesRazorUnitRules() && goingToRepairYard) {
        GroundUnit::checkPos();
        if(!isActive()) return;
    }
    if(garrisonRelocationTarget_ != NONE_ID) {
        const auto* zone = dynamic_cast<const ZoneStructure*>(target.getObjPointer());
        if(zone == nullptr || zone->getObjectID() != garrisonRelocationTarget_
           || !zone->mayEnterGarrison(this)) {
            setTarget(nullptr);
            setForced(false);
            doSetAttackMode(GUARD);
            return;
        }
    }
    // Read occupancy again on arrival: another house may have garrisoned the zone after
    // this Capture started. A stale Capture ends; it never becomes an Attack.
    if(attackMode == CAPTURE) {
        if(auto* zone = dynamic_cast<ZoneStructure*>(target.getObjPointer())) {
            if(zone->heldAgainst(this) && garrisonRelocationTarget_ != zone->getObjectID()) {
                noteZoneCaptureEnded(zone, "held_by_other");
                doSetAttackMode(GUARD);
                return;
            }
            if(!moving && ZoneStructure::garrisonsEnabled() && location.isValid()
               && blockDistance(location, zone->getClosestPoint(location)) <= DuneCity::ZoneGarrison::kEntryDistance) {
                if(zone->captureWithoutGarrison(this) || zone->enterGarrison(this)) return;
                // Full, too damaged, or no longer ours to enter: the order ends here.
                SDL_Log("ZONE_GARRISON: event=refused_at_zone house=%d unit=%u item=%d zone=%u occupants=%d health=%d max_health=%d zone_house=%d cycle=%u",
                        owner->getHouseID(), objectID, itemID, zone->getObjectID(), zone->getGarrisonSize(),
                        zone->getHealth().lround(), zone->getMaxHealth(), zone->getOwner()->getHouseID(),
                        currentGame->getGameCycleCount());
                setTarget(nullptr);
                doSetAttackMode(GUARD);
                return;
            }
        }
    }

    if(moving && !justStoppedMoving) {
        if(++walkFrame > 39) {
            walkFrame = 0;
        }
    }

    if(justStoppedMoving) {
        walkFrame = 0;

        if(currentGameMap->getTile(location)->isSpiceBloom()) {
            currentGameMap->getTile(location)->triggerSpiceBloom(getOwner());
            
            // Check if unit should be destroyed by the bloom
            GameType gameType = currentGame->getGameInitSettings().getGameType();
            bool isImmortal = (!isNetworkGameType(gameType)
                              && gameType != GameType::LoadMultiplayer
                              && currentGame->getGameInitSettings().getGameOptions().immortalHumanPlayer
                              && getOwner() == pLocalHouse);
            
            if(!isImmortal) {
                setHealth(0);
            }
        } else if(currentGameMap->getTile(location)->isSpecialBloom()){
            currentGameMap->getTile(location)->triggerSpecialBloom(getOwner());
        }

        // Zone entry is handled above, from beside the lot; Saboteurs have
        // their own damage/attribution path. A stale step must not reach
        // legacy delete-and-recreate capture or friendly-structure suicide.
        // This also closes legacy capture when the city rule is off or a garrison just left.
        if(const auto* zone = dynamic_cast<const ZoneStructure*>(target.getObjPointer());
           zone != nullptr && (currentGame->isCitySimEnabled() || zone->heldAgainst(this))) return;

        //check to see if close enough to blow up target
        if(target.getObjPointer() != nullptr
            && target.getObjPointer()->isAStructure()
            && (getOwner()->getTeamID() != target.getObjPointer()->getOwner()->getTeamID()))
        {
            Coord   closestPoint;

            closestPoint = target.getObjPointer()->getClosestPoint(location);

            if(blockDistance(location, closestPoint) <= 0.5_fix) {
                StructureBase* pCapturedStructure = target.getStructurePointer();
                if(pCapturedStructure->getHealthColor() == COLOR_RED
                   || (currentGame->usesRazorUnitRules() && itemID == Unit_GasInfantry)) {
                    House* pOwner = pCapturedStructure->getOwner();
                    int targetID = pCapturedStructure->getItemID();
                    int posX = pCapturedStructure->getX();
                    int posY = pCapturedStructure->getY();
                    int origHouse = pCapturedStructure->getOriginalHouseID();
                    const int productionHouse = pCapturedStructure->getProductionHouseID();
                    int oldHealth = lround(pCapturedStructure->getHealth());
                    bool isSelected = pCapturedStructure->isSelected();
                    bool isSelectedByOtherPlayer = pCapturedStructure->isSelectedByOtherPlayer();

                    FixPoint capturedSpice = 0;

                    UnitBase* pContainedUnit = nullptr;
                    struct CapturedCargo { int id; int technology; FixPoint health; FixPoint spice; };
                    std::array<CapturedCargo, 2> additionalCargo{};
                    std::size_t additionalCargoCount = 0;
                    if(ModManager::instance().isTornieFamilyContentActive() && targetID == Structure_Doublefinery) {
                        for(auto* unit : static_cast<Refinery*>(pCapturedStructure)->getContainedHarvesters()) {
                            additionalCargo[additionalCargoCount++] = {unit->getItemID(), unit->getProductionHouseID(),
                                unit->getHealth(), harvesterGetAmountOfSpice(unit)};
                        }
                    }

                    if((targetID == Structure_Silo || targetID == Structure_Refinery
                        || (ModManager::instance().isTornieFamilyContentActive() && targetID == Structure_Doublefinery))
                       && pOwner->getCapacity() > 0) {
                        capturedSpice = currentGame->objectData.data[targetID][pOwner->getHouseID()].capacity
                            * (pOwner->getEarnedCredits() / pOwner->getCapacity());
                    }
                    if(targetID == Structure_Refinery) {
                        Refinery* pRefinery = static_cast<Refinery*>(pCapturedStructure);
                        if(pRefinery->isFree() == false) {
                            pContainedUnit = pRefinery->getContainedHarvester();
                        }
                    } else if(pCapturedStructure->getItemID() == Structure_RepairYard) {
                        RepairYard* pRepairYard = static_cast<RepairYard*>(pCapturedStructure);
                        if(pRepairYard->isFree() == false) {
                            pContainedUnit = pRepairYard->getRepairUnit();
                        }
                    }

                    Uint32 containedUnitID = NONE_ID;
                    FixPoint containedUnitHealth = 0;
                    FixPoint containedHarvesterSpice = 0;
                    int containedTechnology = origHouse;
                    if(pContainedUnit != nullptr) {
                        containedUnitID = pContainedUnit->getItemID();
                        containedUnitHealth = pContainedUnit->getHealth();
                        containedTechnology = pContainedUnit->getProductionHouseID();
                        if(isHarvesterLikeUnit(containedUnitID)) {
                            containedHarvesterSpice = harvesterGetAmountOfSpice(pContainedUnit);
                        }

                        // will be destroyed by the captured structure
                        pContainedUnit = nullptr;
                    }

                    // remove all other infantry units capturing this building
                    GameType gameType = currentGame->getGameInitSettings().getGameType();
                    bool immortalityEnabled = (!isNetworkGameType(gameType)
                                              && gameType != GameType::LoadMultiplayer
                                              && currentGame->getGameInitSettings().getGameOptions().immortalHumanPlayer);
                    
                    Coord capturedStructureLocation = pCapturedStructure->getLocation();
                    for(int i = capturedStructureLocation.x; i < capturedStructureLocation.x + pCapturedStructure->getStructureSizeX(); i++) {
                        for(int j = capturedStructureLocation.y; j < capturedStructureLocation.y + pCapturedStructure->getStructureSizeY(); j++) {

                            // make a copy of infantry list to avoid problems of modifying the list during iteration (!)
                            const auto infantryList = currentGameMap->getTile(i,j)->getInfantryList();
                            for(const Uint32& infantryID : infantryList) {
                                if(infantryID != getObjectID()) {
                                    ObjectBase* pObject = currentGame->getObjectManager().getObject(infantryID);
                                    if(pObject->getLocation() == Coord(i,j)) {
                                        // Don't destroy immortal human infantry
                                        bool isImmortal = immortalityEnabled && (pObject->getOwner() == pLocalHouse);
                                        if(!isImmortal) {
                                            pObject->destroy();
                                        }
                                    }
                                }
                            }

                        }
                    }

                    AchievementEvents::captured(getOwner(), pOwner);
                    if(getOwner() == pLocalHouse) soundPlayer->playVoice(StructureCaptured, pLocalHouse->getHouseID());
                    else if(pOwner == pLocalHouse) soundPlayer->playVoice(OwnStructureCaptured, pLocalHouse->getHouseID());
                    if(!immortalityEnabled || getOwner() != pLocalHouse) AchievementEvents::lost(this);
                    const auto* oldWindtrap = dynamic_cast<const WindTrap*>(pCapturedStructure);
                    const bool upgradedWindtrap = ModManager::instance().isTornieFamilyContentActive()
                        && oldWindtrap && oldWindtrap->isPowerUpgraded();
                    const bool scoutpostConversion = pCapturedStructure->isScoutpostConversion();

                    // Transfer its share before removing capacity, so it is not
                    // discarded by the cap and then charged a second time.
                    capturedSpice = pOwner->takeCredits(capturedSpice);

                    // destroy captured structure ...
                    pCapturedStructure->setHealth(0);
                    delete pCapturedStructure;

                    // ... and create a new one
                    StructureBase* pNewStructure = owner->placeStructure(
                        NONE_ID, targetID, posX, posY, false, true, productionHouse);

                    pNewStructure->setOriginalHouseID(origHouse);
                    pNewStructure->setHealth(oldHealth);
                    if(ModManager::instance().isTornieFamilyContentActive()) {
                        if(auto* windtrap = dynamic_cast<WindTrap*>(pNewStructure)) windtrap->inheritPowerUpgrade(upgradedWindtrap);
                        if(scoutpostConversion) pNewStructure->markScoutpostConversion();
                    }
                    if(isSelected == true) {
                        pNewStructure->setSelected(true);
                        currentGame->getSelectedList().insert(pNewStructure->getObjectID());
                        currentGame->selectionChanged();
                    }

                    if(isSelectedByOtherPlayer == true) {
                        pNewStructure->setSelectedByOtherPlayer(true);
                        currentGame->getSelectedByOtherPlayerList().insert(pNewStructure->getObjectID());
                    }

                    if(containedUnitID != NONE_ID) {
                        UnitBase* pNewUnit = owner->createUnit(containedUnitID, false, containedTechnology);

                        pNewUnit->setRespondable(false);
                        pNewUnit->setActive(false);
                        pNewUnit->setVisible(VIS_ALL, false);
                        pNewUnit->setHealth(containedUnitHealth);

                        if(isHarvesterLikeUnit(pNewUnit->getItemID())) {
                            harvesterSetAmountOfSpice(pNewUnit, containedHarvesterSpice);
                        }

                        if(pNewStructure->getItemID() == Structure_Refinery) {
                            Refinery* pRefinery = static_cast<Refinery*>(pNewStructure);
                            pRefinery->book();
                            pRefinery->assignHarvester(static_cast<TrackedUnit*>(pNewUnit));
                        } else if(pNewStructure->getItemID() == Structure_RepairYard) {
                            RepairYard* pRepairYard = static_cast<RepairYard*>(pNewStructure);
                            pRepairYard->book();
                            pRepairYard->assignUnit(pNewUnit);
                        }
                    }
                    for(std::size_t i = 0; i < additionalCargoCount; ++i) {
                        const auto& cargo = additionalCargo[i];
                        UnitBase* unit = owner->createUnit(cargo.id, false, cargo.technology);
                        unit->setRespondable(false);
                        unit->setActive(false);
                        unit->setVisible(VIS_ALL, false);
                        unit->setHealth(cargo.health);
                        harvesterSetAmountOfSpice(unit, cargo.spice);
                        auto* refinery = static_cast<Refinery*>(pNewStructure);
                        refinery->book();
                        refinery->assignHarvester(static_cast<TrackedUnit*>(unit));
                    }

                    // steal credits
                    owner->addCredits(capturedSpice, false);
                    owner->updateBuildLists();

                } else {
                    int damage = lround(std::min(pCapturedStructure->getHealth()/2, getHealth()*2));
                    pCapturedStructure->handleDamage(damage, NONE_ID, getOwner());
                }
                
                // Check if engineer/infantry should be destroyed after capture
                GameType gameType = currentGame->getGameInitSettings().getGameType();
                bool isImmortal = (!isNetworkGameType(gameType)
                                  && gameType != GameType::LoadMultiplayer
                                  && currentGame->getGameInitSettings().getGameOptions().immortalHumanPlayer
                                  && getOwner() == pLocalHouse);
                
                if(!isImmortal) {
                    // destroy unit indirectly (normal behavior: engineer is consumed)
                    AchievementEvents::lost(this);
                    setTarget(nullptr);
                    setHealth(0);
                    if(currentGame->usesRazorUnitRules()) setVisible(VIS_ALL, false);
                } else {
                    // Immortal engineer survives the capture attempt
                    setTarget(nullptr);
                    if(ModManager::instance().isTornieFamilyContentActive() && attackMode == SABOTAGE) {
                        setForced(false);
                        clearPath();
                        setDestination(location);
                        findTargetTimer = 0;
                    } else {
                        doMove2Pos(guardPoint, false);
                    }
                }
                return;
            }
        } else if(target.getObjPointer() != nullptr && target.getObjPointer()->isAStructure())  {
            Coord   closestPoint;
            closestPoint = target.getObjPointer()->getClosestPoint(location);

            if(blockDistance(location, closestPoint) <= 0.5_fix) {
                // Check if infantry should be destroyed (saboteur case)
                GameType gameType = currentGame->getGameInitSettings().getGameType();
                bool isImmortal = (!isNetworkGameType(gameType)
                                  && gameType != GameType::LoadMultiplayer
                                  && currentGame->getGameInitSettings().getGameOptions().immortalHumanPlayer
                                  && getOwner() == pLocalHouse);
                
                if(!isImmortal) {
                    // destroy unit indirectly (saboteur blows up structure)
                    setTarget(nullptr);
                    setHealth(0);
                    if(currentGame->usesRazorUnitRules()) setVisible(VIS_ALL, false);
                } else {
                    // Immortal saboteur survives the attack
                    setTarget(nullptr);
                    doMove2Pos(guardPoint, false);
                }
                return;
            }
        }
    }
}

void InfantryBase::handleDamage(int damage, Uint32 damagerID, House* damagerOwner,
                                const DeviationReward::Provenance& provenance) {
    GroundUnit::handleDamage(damage, damagerID, damagerOwner, provenance);
    breakUpSquad();
}

void InfantryBase::breakUpSquad() {
    if((itemID != Unit_Infantry && itemID != Unit_Troopers) || !currentGame->fieldsSquads()
       || !currentGame->megaDriveRules().squadsBreakUp || getHealth() <= 0 || getHealth()*2 >= getMaxHealth()) return;
    // The same object goes on under the single man's item, with its orders. Nobody is counted as lost.
    House* original = currentGame->getHouse(originalHouseID);
    original->cancelCreatedUnit(itemID);
    itemID = itemID == Unit_Infantry ? Unit_Soldier : Unit_Trooper;
    original->incrementUnits(itemID, false);
    graphicID = itemID == Unit_Soldier ? ObjPic_Soldier : ObjPic_Trooper;
    graphic = pGFXManager->getObjPic(graphicID, getOwner()->getHouseID());
    numImagesY = 3;
    setHealth(getMaxHealth());
}

void InfantryBase::destroy() {
    // Zone Garrisons: a soldier killed on its way into a zone (the match log accounts for every order).
    if(attackMode == CAPTURE && ZoneStructure::garrisonsEnabled()) {
        if(const auto* zone = dynamic_cast<const ZoneStructure*>(target.getObjPointer())) {
            SDL_Log("ZONE_GARRISON: event=died_on_way house=%d unit=%u item=%d zone=%u cycle=%u",
                    owner->getHouseID(), objectID, itemID, zone->getObjectID(), currentGame->getGameCycleCount());
        }
    }
    if(currentGameMap->tileExists(location) && isVisible()) {
        Tile* pTile = currentGameMap->getTile(location);
        // A Mega Drive squad leaves one body per man; its picture, not its item, says whether it is a squad.
        // Its Saboteur blows himself to pieces, also when he is run over.
        const int bodies = !currentGame->usesRazorUnitRules() ? 1 : itemID == Unit_Saboteur ? 0
            : (graphicID == ObjPic_Infantry || graphicID == ObjPic_Troopers || graphicID == ObjPic_GasInfantry) ? 3 : 1;

        if(pTile->hasANonInfantryGroundObject() == true) {
            if(pTile->getNonInfantryGroundObject()->isAUnit()) {
                // squashed
                for(int body = 0; body < bodies; ++body) {
                    const Coord offset = bodies == 1 ? Coord(0, 0)
                        : (body == 0 ? Coord(-5, 3) : body == 1 ? Coord(5, 3) : Coord(0, -5));
                    pTile->assignDeadUnit(currentGame->randomGen.randBool()
                        ? DeadUnit_Infantry_Squashed1 : DeadUnit_Infantry_Squashed2,
                        owner->getHouseID(), Coord(lround(realX), lround(realY)) + offset);
                }

                if(isVisible(getOwner()->getTeamID())) {
                    soundPlayer->playSoundAt(Sound_Squashed,location);
                }
            } else {
                // this unit has captured a building
            }

        } else if(fallsWhenDestroyed()) {
            // "normal" dead
            for(int body = 0; body < bodies; ++body) {
                const Coord offset = bodies == 1 ? Coord(0, 0)
                    : (body == 0 ? Coord(-5, 3) : body == 1 ? Coord(5, 3) : Coord(0, -5));
                pTile->assignDeadUnit(DeadUnit_Infantry, owner->getHouseID(),
                    Coord(lround(realX), lround(realY)) + offset,
                    pGFXManager->recordEnhancedInfantryFall(
                        getItemID(), owner->getHouseID(), drawnAngle, currentGame->getGameTime()));
            }

            if(isVisible(getOwner()->getTeamID())) {
                soundPlayer->playSoundAt(getRandomOf({Sound_Scream1,Sound_Scream2,Sound_Scream3,Sound_Scream4,Sound_Scream5,Sound_Trumpet}),location);
            }
        }
    }

    GroundUnit::destroy();
}

Coord InfantryBase::movementEndpoint() const {
    Coord end = GroundUnit::movementEndpoint();
    end += subTileOffset(tilePosition);
    return end;
}

void InfantryBase::move() {
    if(moveDynastyStep()) return;
    if(!moving && !justStoppedMoving && (((currentGame->getGameCycleCount() + getObjectID()) % 512) == 0)) {
        currentGameMap->viewMap(owner->getHouseID(), location, getViewRange());
    }

    if(moving && !justStoppedMoving) {
        realX += xSpeed;
        realY += ySpeed;


        // check if unit is on the first half of the way
        FixPoint fromDistanceX;
        FixPoint fromDistanceY;
        FixPoint toDistanceX;
        FixPoint toDistanceY;

        const FixPoint epsilon = 3.75_fix;

        if(location != nextSpot) {
            FixPoint abstractDistanceX = FixPoint::abs(location.x*TILESIZE + TILESIZE/2 - (realX-bumpyOffsetX));
            FixPoint abstractDistanceY = FixPoint::abs(location.y*TILESIZE + TILESIZE/2 - (realY-bumpyOffsetY));

            fromDistanceX = FixPoint::abs(location.x*TILESIZE + TILESIZE/2 + subTileOffset(oldTilePosition).x - (realX-bumpyOffsetX));
            fromDistanceY = FixPoint::abs(location.y*TILESIZE + TILESIZE/2 + subTileOffset(oldTilePosition).y - (realY-bumpyOffsetY));
            toDistanceX = FixPoint::abs(nextSpot.x*TILESIZE + TILESIZE/2 + subTileOffset(tilePosition).x - (realX-bumpyOffsetX));
            toDistanceY = FixPoint::abs(nextSpot.y*TILESIZE + TILESIZE/2 + subTileOffset(tilePosition).y - (realY-bumpyOffsetY));

            // check if unit is half way out of old tile
            if((abstractDistanceX >= TILESIZE/2 + epsilon) || (abstractDistanceY >= TILESIZE/2 + epsilon)) {
                // let something else go in
                unassignFromMap(location);
                oldLocation = location;
                location = nextSpot;
                if(auto* spatialGrid = currentGame->getSpatialGrid()) {
                    spatialGrid->move(*this, getGridHandle(), oldLocation, location);
                }

                currentGameMap->viewMap(owner->getHouseID(), location, getViewRange());
            }

        } else {
            fromDistanceX = FixPoint::abs(oldLocation.x*TILESIZE + TILESIZE/2 + subTileOffset(oldTilePosition).x - (realX-bumpyOffsetX));
            fromDistanceY = FixPoint::abs(oldLocation.y*TILESIZE + TILESIZE/2 + subTileOffset(oldTilePosition).y - (realY-bumpyOffsetY));
            toDistanceX = FixPoint::abs(location.x*TILESIZE + TILESIZE/2 + subTileOffset(tilePosition).x - (realX-bumpyOffsetX));
            toDistanceY = FixPoint::abs(location.y*TILESIZE + TILESIZE/2 + subTileOffset(tilePosition).y - (realY-bumpyOffsetY));

            Coord   wantedReal;
            wantedReal.x = nextSpot.x*TILESIZE + TILESIZE/2 + subTileOffset(tilePosition).x;
            wantedReal.y = nextSpot.y*TILESIZE + TILESIZE/2 + subTileOffset(tilePosition).y;

            if( (FixPoint::abs(wantedReal.x - (realX-bumpyOffsetX)) <= FixPoint::abs(xSpeed)/2 + epsilon)
                && (FixPoint::abs(wantedReal.y - (realY-bumpyOffsetY)) <= FixPoint::abs(ySpeed)/2 + epsilon) ) {
                realX = wantedReal.x;
                realY = wantedReal.y;
                bumpyOffsetX = 0;
                bumpyOffsetY = 0;

                if(forced && (location == destination) && !target) {
                    setForced(false);
                }

                moving = false;
                justStoppedMoving = true;

                oldLocation.invalidate();
            }
        }

        bumpyMovementOnRock(fromDistanceX, fromDistanceY, toDistanceX, toDistanceY);

    } else {
        justStoppedMoving = false;
    }

    checkPos();
}


void InfantryBase::setLocation(int xPos, int yPos) {
    if(currentGameMap->tileExists(xPos, yPos) || ((xPos == INVALID_POS) && (yPos == INVALID_POS))) {
        oldTilePosition = tilePosition = INVALID_POS;
        GroundUnit::setLocation(xPos, yPos);

        realX += subTileOffset(tilePosition).x;
        realY += subTileOffset(tilePosition).y;
    }
}

void InfantryBase::setSpeeds() {
    if(oldTilePosition == INVALID_POS) {
        SDL_Log("Warning: InfantryBase::setSpeeds(): Infantry tile position == INVALID_POS.");
    } else if(tilePosition == oldTilePosition) {
        // havent changed infantry position
        GroundUnit::setSpeeds();
    } else {

        int sx = subTileOffset(oldTilePosition).x;
        int sy = subTileOffset(oldTilePosition).y;

        int dx = 0;
        int dy = 0;
        switch(drawnAngle) {
            case RIGHT:     dx += TILESIZE;                 break;
            case RIGHTUP:   dx += TILESIZE; dy -= TILESIZE; break;
            case UP:                        dy -= TILESIZE; break;
            case LEFTUP:    dx -= TILESIZE; dy -= TILESIZE; break;
            case LEFT:      dx -= TILESIZE;                 break;
            case LEFTDOWN:  dx -= TILESIZE; dy += TILESIZE; break;
            case DOWN:                      dy += TILESIZE; break;
            case RIGHTDOWN: dx += TILESIZE; dy += TILESIZE; break;
        }

        dx += subTileOffset(tilePosition).x;
        dy += subTileOffset(tilePosition).y;

        dx -= sx;
        dy -= sy;

        FixPoint scale = getTerrainAdjustedSpeed()/FixPoint::sqrt((dx*dx + dy*dy));
        xSpeed = dx*scale;
        ySpeed = dy*scale;
    }
}

void InfantryBase::squash() {
    destroy();
    return;
}

void InfantryBase::playConfirmSound() {
    soundPlayer->playVoice(getRandomOf({MovingOut,InfantryOut}), getOwner()->getHouseID());
}

void InfantryBase::playSelectSound() {
    soundPlayer->playVoice(YesSir, getOwner()->getHouseID());
}
