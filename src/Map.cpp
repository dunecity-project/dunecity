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

#include <dunecity/CityAircraftPolicy.h>
#include <Map.h>
#include <DynastyProjectile.h>
#include <OrdinaryDamagePolicy.h>
#include <misc/RazorMissionRules.h>
#include <misc/format.h>
#include <FileClasses/INIFile.h>
#include <InfantryBalance.h>
#include <dunecity/CityConstants.h>
#include <dunecity/RefineryPlacement.h>

#include <globals.h>

#include <Game.h>
#include <House.h>
#include <ScreenBorder.h>
#include <sand.h>
#include <mod/ModManager.h>
#include <misc/SpiceGeneration.h>

#include <units/UnitBase.h>
#include <units/RazorMovement.h>
#include <misc/RazorTerrainRomData.h>
#include <misc/FullVersionTerrainRomData.h>
#include <misc/SegaOriginalTerrainRomData.h>
#include <misc/TournamentEditionTerrainRomData.h>
#include <units/HarvesterHelpers.h>
#include <units/InfantryBase.h>
#include <units/AirUnit.h>
#include <units/SandWorm.h>
#include <structures/StructureBase.h>

#include <climits>
#include <algorithm>
#include <stack>
#include <set>


Map::Map(int xSize, int ySize)
 : sizeX(xSize), sizeY(ySize), lastSinglySelectedObject(nullptr), pathingRevision(0) {

    tiles.resize(sizeX * sizeY);

    init_tile_location();
    rebuildObjectTiles();
    rebuildSpiceTiles();
}


Map::~Map() = default;

void Map::load(InputStream& stream) {
    invalidateTerrainConnectivity();
    sizeX = stream.readSint32();
    sizeY = stream.readSint32();

    tiles.clear();
    tiles.resize(sizeX * sizeY);

    for (auto& tile : tiles)
        tile.load(stream);

    init_tile_location();
    rebuildActiveDeadUnitTiles();
    rebuildObjectTiles();
    rebuildSpiceTiles();
}

namespace {
// Object assignments to a tile that belongs to no current map (see Map::noteObjectAssigned).
Uint64 untrackedObjectAssignments = 0;
// Spice changes on a tile that belongs to no current map (see Map::noteSpiceChanged).
Uint64 untrackedSpiceChanges = 0;
}

size_t Map::tileIndexOf(const Tile& tile) const noexcept {
    const Tile* base = tiles.data();
    if (&tile < base || &tile >= base + tiles.size()) return static_cast<size_t>(-1);
    return static_cast<size_t>(&tile - base);
}

void Map::noteObjectAssigned(const Tile& tile) {
    const size_t index = currentGameMap ? currentGameMap->tileIndexOf(tile) : static_cast<size_t>(-1);
    if (index == static_cast<size_t>(-1)) {
        ++untrackedObjectAssignments;
        return;
    }
    currentGameMap->objectTiles[index >> 6] |= Uint64(1) << (index & 63);
}

void Map::noteObjectReleased(const Tile& tile) {
    if (tile.hasAnObject() || currentGameMap == nullptr) return;
    const size_t index = currentGameMap->tileIndexOf(tile);
    if (index != static_cast<size_t>(-1))
        currentGameMap->objectTiles[index >> 6] &= ~(Uint64(1) << (index & 63));
}

void Map::rebuildObjectTiles() {
    objectTiles.assign((tiles.size() + 63) / 64, 0);
    for (size_t index = 0; index < tiles.size(); ++index)
        if (tiles[index].hasAnObject()) objectTiles[index >> 6] |= Uint64(1) << (index & 63);
    objectTilesUntrackedMark = untrackedObjectAssignments;
}

const Uint64* Map::objectTileBits() const noexcept {
    if (this != currentGameMap || objectTilesUntrackedMark != untrackedObjectAssignments
        || objectTiles.size() != (tiles.size() + 63) / 64) return nullptr;
    return objectTiles.data();
}

void Map::noteSpiceChanged(const Tile& tile) {
    const size_t index = currentGameMap ? currentGameMap->tileIndexOf(tile) : static_cast<size_t>(-1);
    if (index == static_cast<size_t>(-1) || (index >> 6) >= currentGameMap->spiceTiles.size()) {
        ++untrackedSpiceChanges;
        return;
    }
    Uint64& word = currentGameMap->spiceTiles[index >> 6];
    const Uint64 bit = Uint64(1) << (index & 63);
    word = tile.hasSpice() ? (word | bit) : (word & ~bit);
}

void Map::rebuildSpiceTiles() {
    spiceTiles.assign((tiles.size() + 63) / 64, 0);
    for (size_t index = 0; index < tiles.size(); ++index)
        if (tiles[index].hasSpice()) spiceTiles[index >> 6] |= Uint64(1) << (index & 63);
    spiceTilesUntrackedMark = untrackedSpiceChanges;
}

const Uint64* Map::spiceTileBits() {
    if (this != currentGameMap) return nullptr;
    if (spiceTilesUntrackedMark != untrackedSpiceChanges || spiceTiles.size() != (tiles.size() + 63) / 64)
        rebuildSpiceTiles();
    return spiceTiles.data();
}

void Map::registerDeadUnitTile(Tile& tile) {
    if (tile.isDeadUnitRegistered()) return;

    tile.setDeadUnitRegistered(true);
    activeDeadUnitTiles.push_back(static_cast<Uint32>(tile_index(tile.location.x, tile.location.y)));
}

void Map::updateActiveDeadUnitTiles() {
    // Tile::update() only ages this tile's own timers, so the order of the
    // list cannot affect the result; it is kept stable anyway. Tiles emptied
    // by clearTerrain()/setRoad() are simply dropped on the pass that sees them.
    size_t kept = 0;
    for (size_t i = 0; i < activeDeadUnitTiles.size(); ++i) {
        const Uint32 index = activeDeadUnitTiles[i];
        Tile& tile = tiles[index];

        tile.update();

        if (tile.hasDeadUnits()) {
            activeDeadUnitTiles[kept++] = index;
        } else {
            tile.setDeadUnitRegistered(false);
        }
    }

    activeDeadUnitTiles.resize(kept);
}

void Map::rebuildActiveDeadUnitTiles() {
    activeDeadUnitTiles.clear();

    for (size_t index = 0; index < tiles.size(); ++index) {
        tiles[index].setDeadUnitRegistered(false);
        if (tiles[index].hasDeadUnits()) {
            tiles[index].setDeadUnitRegistered(true);
            activeDeadUnitTiles.push_back(static_cast<Uint32>(index));
        }
    }
}

void Map::save(OutputStream& stream) const {
    stream.writeSint32(sizeX);
    stream.writeSint32(sizeY);

    for (auto& tile : tiles)
        tile.save(stream);
}

void Map::init_tile_location() {
    for (auto i = 0; i < sizeX; ++i) {
        for (auto j = 0; j < sizeY; ++j) {
            tiles[tile_index(i, j)].location = Coord(i, j);
        }
    }
}

void Map::incrementPathingRevision() noexcept {
    ++pathingRevision;
}

void Map::ensureTerrainConnectivity() const {
    if (!vehicleTerrainRegions.empty()) return;
    vehicleTerrainRegions.assign(tiles.size(), 0);
    ++terrainConnectivityBuilds;
    std::vector<Coord> pending;
    pending.reserve(tiles.size());
    int region=0;
    for (const auto& tile:tiles) {
        if (tile.isMountain() || vehicleTerrainRegions[tile_index(tile.location.x,tile.location.y)]) continue;
        ++region;
        pending.clear();
        pending.push_back(tile.location);
        vehicleTerrainRegions[tile_index(tile.location.x,tile.location.y)]=region;
        for (size_t i=0;i<pending.size();++i) {
            const Coord point=pending[i];
            // Match A*'s eight-neighbour movement, including diagonal openings.
            for (int angle=0;angle<NUM_ANGLES;++angle) {
                const Coord next=getMapPos(angle,point);
                if (!tileExists(next)) continue;
                const int index=tile_index(next.x,next.y);
                if (vehicleTerrainRegions[index] || tiles[index].isMountain()) continue;
                vehicleTerrainRegions[index]=region;
                pending.push_back(next);
            }
        }
    }
}

int Map::vehicleTerrainRegion(const Coord& at) const {
    if (!tileExists(at)) return 0;
    ensureTerrainConnectivity();
    return vehicleTerrainRegions[tile_index(at.x,at.y)];
}

int Map::vehicleStartRegion(const Coord& at) const {
    int region = vehicleTerrainRegion(at);
    for(int angle = 0; region == 0 && angle < NUM_ANGLES; ++angle) region = vehicleTerrainRegion(getMapPos(angle, at));
    return region;
}

bool Map::terrainAttackReachable(const ObjectBase& seeker, const ObjectBase& target) const {
    // Infantry climb mountains; flying/underground units have their own rules.
    if (!seeker.isAGroundUnit() || static_cast<const UnitBase&>(seeker).crossesMountains() || seeker.getItemID()==Unit_Sandworm) return true;
    const Coord from=seeker.getLocation(), goal=target.getClosestPoint(from);
    if (!tileExists(from) || !tileExists(goal)) return false;
    const int range=seeker.getWeaponRange();
    if (blockDistance(from,goal)<=range) return true; // Can already shoot across a ridge.
    ensureTerrainConnectivity();
    const int region=vehicleStartRegion(from);
    if (!region) return false;
    if (vehicleTerrainRegions[tile_index(goal.x,goal.y)]==region) return true;
    // Reaching a firing position is sufficient: the target itself may stand
    // on mountains, or a building may straddle several terrain components.
    const Coord origin=target.getLocation();
    const Coord size=target.isAStructure()
        ? static_cast<const StructureBase&>(target).getStructureSize() : Coord(1,1);
    for (int y=std::max(0,origin.y-range);y<std::min(sizeY,origin.y+size.y+range);++y)
        for (int x=std::max(0,origin.x-range);x<std::min(sizeX,origin.x+size.x+range);++x) {
            if (vehicleTerrainRegions[tile_index(x,y)]!=region) continue;
            const Coord point(x,y);
            if (blockDistance(point,target.getClosestPoint(point))<=range) return true;
        }
    return false;
}

void Map::createSandRegions() {
    std::stack<Tile*> tileQueue;
    std::vector<bool> visited(tiles.size());

    for (auto& tile : tiles)
        tile.setSandRegion(NONE_ID);

    Uint32 region = 0;
    for (auto& tile : tiles) {
        if (!tile.isRock() && !visited[tile_index(tile.location.x, tile.location.y)]) {
            tileQueue.push(&tile);

            while (!tileQueue.empty()) {
                const auto pTile = tileQueue.top();
                tileQueue.pop();

                pTile->setSandRegion(region);
                for (auto angle = 0; angle < NUM_ANGLES; angle++) {
                    const auto pos = getMapPos(angle, pTile->location);

                    if (!tileExists(pos))
                        continue;

                    const auto index = tile_index(pos.x, pos.y);

                    const auto tile_angle = &tiles[index];

                    if (!tile_angle->isRock() && !visited[index]) {
                        tileQueue.push(tile_angle);
                        visited[index] = true;
                    }
                }
            }
            region++;
        }
    }
}

void Map::loadMegaDriveMetatiles(const INIFile& inifile) {
    if(!inifile.hasSection("MEGADRIVE_TILES")) return;
    megaDriveMetatileSheet = inifile.getStringValue("MEGADRIVE_TILES", "Sheet", "") == "dynasty" ? 1 : 0;
    const auto hexNibble = [](char ch) -> int {
        if(ch >= '0' && ch <= '9') return ch - '0';
        if(ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
        if(ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
        return -1;
    };
    for(int y = 0; y < sizeY; ++y) {
        const std::string rowKey = fmt::sprintf("%.3d", y);
        const std::string terrainRow = inifile.getStringValue("MAP", rowKey);
        const std::string hexRow = inifile.getStringValue("MEGADRIVE_TILES", rowKey);
        const int cols = std::min({sizeX, static_cast<int>(terrainRow.size()), static_cast<int>(hexRow.size() / 2)});
        for(int x = 0; x < cols; ++x) {
            const int hi = hexNibble(hexRow[static_cast<size_t>(x) * 2]);
            const int lo = hexNibble(hexRow[static_cast<size_t>(x) * 2 + 1]);
            if(hi < 0 || lo < 0) continue;
            int terrain;
            switch(terrainRow[static_cast<size_t>(x)]) {
                case '-': terrain = Terrain_Sand; break;
                case '^': terrain = Terrain_Dunes; break;
                case '%': terrain = Terrain_Rock; break;
                case '@': terrain = Terrain_Mountain; break;
                default: continue;  // Spice and blooms change in play: always the normal rendering.
            }
            setMegaDriveMetatile(x, y, static_cast<Uint8>((hi << 4) | lo), terrain);
        }
    }
}

void Map::leaveCrater(const Coord& pos) {
    Tile* tile = getTile_internal(pos.x, pos.y);
    if(tile == nullptr || tile->hasAStructure()) return;
    if(tile->getType() == Terrain_Slab) {
        // The hack puts bare rock where the slab was.
        tile->setType(Terrain_Rock);
        tile->setOwner(NONE_ID);
        return;
    }
    if(tile->getDestroyedStructureTile() == DestroyedStructure_Wall) {
        tile->setDestroyedStructureTile(DestroyedStructure_None);
        return;
    }
    const bool rock = tile->getType() == Terrain_Rock;
    if(!rock && tile->getType() != Terrain_Sand && !tile->isDunes() && !tile->isSpice()) return;
    // Dark craters on rock, the light ones on everything that has sand in it, rock edges included.
    const auto kind = rock && isBuildableRock(pos.x, pos.y) ? Tile::Terrain_RockDamage : Tile::Terrain_SandDamage;
    if(!tile->growCrater(kind))
        tile->addDamage(kind, currentGame->randomGen.rand(0, 1), pos * TILESIZE + Coord(TILESIZE/2, TILESIZE/2));
}

void Map::damage(Uint32 damagerID, House* damagerOwner, const Coord& realPos, Uint32 bulletID, FixPoint damage, int damageRadius, bool air, bool affectTerrain, Uint32 interceptedAirUnit,
                 const DeviationReward::Provenance& provenance, const QuantBotMissionAuthority::Origin& captureOrigin) {
    const bool dynastyBlast = DynastyProjectile::parameters(bulletID).step != 0
        || (bulletID == Unit_Devastator && currentGame->usesRazorUnitRules() && RazorMissionRules::wreckBlows(Unit_Devastator))
        || (bulletID == Bullet_ShellTurret && air);
    const auto blastDistance = [&](Coord point) {
        return dynastyBlast ? DynastyProjectile::distance(point*4, realPos*4)/4
                            : lround(distanceFrom(point, realPos));
    };
    // An ordinary gun, shell or rocket impact scores its ground victims from
    // OrdinaryDamagePolicy instead. This is a separate question from dynastyBlast, which also
    // decides whether the air layer is reachable at all: the anti-air behaviour, the target
    // eligibility and every special path below are left exactly as they were.
    const bool ordinaryGroundBlast = OrdinaryDamagePolicy::ordinaryBlast(bulletID);
    // The weapon category follows the shot, not its shooter's present owner. The provenance
    // snapshot records the natural source type at firing time, so it survives the shooter's
    // death, its reversion and its recapture. Shots without a snapshot - a save written before
    // provenance existed, or a direct engine call - fall back to the live damager.
    const Uint32 damageSourceItemID = [&]() -> Uint32 {
        if(provenance.sourceItemID != NONE_ID) return provenance.sourceItemID;
        if(damagerID == NONE_ID) return NONE_ID;
        const auto* pDamager = currentGame->getObjectManager().getObject(damagerID);
        return pDamager ? static_cast<Uint32>(pDamager->getItemID()) : NONE_ID;
    }();
    const Uint32 ordinarySourceItemID = ordinaryGroundBlast ? damageSourceItemID : NONE_ID;
    // Match-wide, from the settings the game was started with: every peer holds the same value
    // and the save carries it, so a shot already in the air lands under the rules it was fired
    // under. Only ordinary ground damage reads it.
    const auto ordinaryDamageMode = currentGame->ordinaryDamageMode();
    const auto location = Coord(realPos.x/TILESIZE, realPos.y/TILESIZE);
    const auto* burstTile = getTile_internal(location.x, location.y);
    // Remember the impact before applying damage: the wall can be destroyed
    // before the shooter is visited. Other nearby units still take splash.
    const auto* obstacle = burstTile && ModManager::instance().isRazorContentActive() ? burstTile->getGroundObject() : nullptr;
    const bool wallHit = obstacle && obstacle->getItemID() == Structure_Wall;
    const bool openSand = burstTile != nullptr && burstTile->getType() == Terrain_Sand && !burstTile->hasAGroundObject();

    std::set<Uint32>    affectedAirUnits;
    std::set<Uint32>    affectedGroundAndUndergroundUnits;

    for(auto i = location.x-2; i <= location.x+2; i++) {
        for(auto j = location.y-2; j <= location.y+2; j++) {
            const auto pTile = getTile_internal(i,j);

            if (!pTile)
                continue;

            affectedAirUnits.insert(pTile->getAirUnitList().begin(), pTile->getAirUnitList().end());
            affectedGroundAndUndergroundUnits.insert(pTile->getInfantryList().begin(), pTile->getInfantryList().end());
            affectedGroundAndUndergroundUnits.insert(pTile->getUndergroundUnitList().begin(), pTile->getUndergroundUnitList().end());
            affectedGroundAndUndergroundUnits.insert(pTile->getNonInfantryGroundObjectList().begin(), pTile->getNonInfantryGroundObjectList().end());
        }
    }

    if(bulletID == Bullet_Sandworm) {
        // A tame worm (Razor/Mega Drive/Tornie) and the Fremen Palace worm never bite their own team.
        const auto* worm = dynamic_cast<const Sandworm*>(currentGame->getObjectManager().getObject(damagerID));
        const bool tameAttack = (worm && (worm->getItemID() == Unit_TameSandworm || worm->isPalaceWorm()));
        for(auto objectID : affectedGroundAndUndergroundUnits) {
            auto pObject = currentGame->getObjectManager().getObject(objectID);
            if(pObject
                && !isSandwormUnit(pObject->getItemID())
                && (!tameAttack || !damagerOwner || pObject->getOwner()->getTeamID() != damagerOwner->getTeamID())
                && (pObject->isAGroundUnit() || pObject->isInfantry())
                && (pObject->getLocation() == location)
                && (worm == nullptr || !worm->spares(*pObject)))
            {
                pObject->setVisible(VIS_ALL, false);
                pObject->handleDamage(lround(damage), damagerID, damagerOwner, provenance);
            }
        }
    } else {
        // The city airplane's bomb (Bullet_Bomb) bursts on the ground: it never damages an
        // aircraft, not the plane that dropped it, another of its house, an ally or an enemy.
        if((air || dynastyBlast) && bulletID != Bullet_Bomb) {
            // air damage
            if(dynastyBlast || bulletID == Bullet_DRocket || bulletID == Bullet_Rocket || bulletID == Bullet_TurretRocket || bulletID == Bullet_SmallRocket) {
                for(auto objectID : affectedAirUnits) {
                    auto pAirUnit = dynamic_cast<AirUnit*>(currentGame->getObjectManager().getObject(objectID));
                    if(pAirUnit == nullptr || (dynastyBlast && pAirUnit->getItemID() == Unit_Frigate)
                       || (air && currentGame->usesRazorUnitRules() && damagerOwner
                           && pAirUnit->getOwner()->getTeamID() == damagerOwner->getTeamID()))
                        continue;

                    const auto centerPoint = pAirUnit->getCenterPoint();
                    // A swept missile collision occurred earlier within this movement
                    // interval. The aircraft has already advanced to the frame endpoint;
                    // use direct-hit damage for that proven contact only.
                    const auto distance = objectID == interceptedAirUnit ? 0 : blastDistance(centerPoint);

                    if(dynastyBlast ? distance >= damageRadius : distance > damageRadius)
                        continue;

                    if(bulletID == Bullet_DRocket) {
                        // Gas converts crewed aircraft, Ornithopters and Carryalls
                        // included; it never removes hit points. One synchronized draw
                        // per eligible target keeps lockstep peers in step.
                        if(RazorMissionRules::gasCanConvert(*pAirUnit)) {
                            if(currentGame->randomGen.randFixPoint() < RazorMissionRules::gasChance(*pAirUnit)) {
                                pAirUnit->deviate(damagerOwner, provenance.known() ? provenance.sourceObjectID : damagerID, captureOrigin);
                            }
                        }
                    } else {
                        const int baseScaled = lround(damage) >> (ordinaryDamageMode == OrdinaryDamagePolicy::Mode::Razor
                            ? OrdinaryDamagePolicy::razorBand(distance) : distance/(TILESIZE/4));
                        const int scaledDamage = RazorMissionRules::scaleUnitDamage(baseScaled, bulletID, damageSourceItemID, *pAirUnit, openSand);
                        const auto healthBefore = pAirUnit->getHealth();
                        pAirUnit->handleDamage(scaledDamage, damagerID, damagerOwner, provenance);
                        
                        // MULTIPLAYER-SAFE: Track rocket hits/kills on ornithopters (after damage)
                        if(pAirUnit->getItemID() == Unit_Ornithopter && healthBefore > 0) {
                            if(bulletID == Bullet_TurretRocket) {
                                currentGame->combatStats.turretRocketsHitOrni++;
                                if(pAirUnit->getHealth() <= 0) {
                                    currentGame->combatStats.turretRocketsKillOrni++;
                                }
                            } else if(bulletID == Bullet_Rocket || bulletID == Bullet_DRocket) {
                                currentGame->combatStats.launcherRocketsHitOrni++;
                                if(pAirUnit->getHealth() <= 0) {
                                    currentGame->combatStats.launcherRocketsKillOrni++;
                                }
                            }
                        }
                    }
                }
            }
        }
        if(!air || (dynastyBlast && !currentGame->usesRazorUnitRules())) {
            // Mega Drive anti-air shots cannot spill into the ground layer.
            for(auto objectID : affectedGroundAndUndergroundUnits) {
                if(wallHit && objectID == damagerID) continue;
                const auto pObject = currentGame->getObjectManager().getObject(objectID);

                if(pObject && pObject->isAStructure()) {
                    auto pStructure = static_cast<StructureBase*>(pObject);

                    const auto topLeftCorner = pStructure->getLocation()*TILESIZE;
                    const auto bottomRightCorner = topLeftCorner + pStructure->getStructureSize()*TILESIZE;

                    if(bulletID != Bullet_DRocket && realPos.x >= topLeftCorner.x && realPos.y >= topLeftCorner.y && realPos.x < bottomRightCorner.x && realPos.y < bottomRightCorner.y) {
                        pStructure->handleDamage(lround(damage), damagerID, damagerOwner, provenance);

                        if( (bulletID == Bullet_LargeRocket || bulletID == Bullet_Rocket || bulletID == Bullet_TurretRocket || bulletID == Bullet_SmallRocket || bulletID == Bullet_Flame || bulletID == Bullet_Bomb)
                            && (pStructure->getHealth() < pStructure->getMaxHealth()/2)) {
                            if(pStructure->getNumSmoke() < 5) {
                                pStructure->addSmoke(realPos, currentGame->getGameCycleCount());
                            }
                        }
                    } else if(bulletID == Bullet_Bomb && damageRadius > TILESIZE/2 && damagerOwner != nullptr
                              && pStructure->getOwner()->getTeamID() != damagerOwner->getTeamID()) {
                        // The city airplane's heavy bomb splashes a building of another team it
                        // just missed (CityAircraft::stickBuildingDamage); never the bomber's own side.
                        const int dx = std::max({topLeftCorner.x - realPos.x, 0, realPos.x - (bottomRightCorner.x - 1)});
                        const int dy = std::max({topLeftCorner.y - realPos.y, 0, realPos.y - (bottomRightCorner.y - 1)});
                        const int offFootprint = static_cast<int>(lround(sqrt(static_cast<double>(dx*dx + dy*dy))));
                        if(offFootprint <= damageRadius) {
                            const int splash = DuneCity::CityAircraft::stickBuildingDamage(
                                lround(damage), std::max(1, offFootprint), TILESIZE,
                                DuneCity::CityAircraft::stickBuildingSplashPercent());
                            if(splash > 0) pStructure->handleDamage(splash, damagerID, damagerOwner, provenance);
                        }
                    }
                } else if(pObject && pObject->isAUnit()) {
                    const auto pUnit = static_cast<UnitBase*>(pObject);

                    const auto centerPoint = pUnit->getCenterPoint();
                    // Ordinary impacts use the Dynasty blast metric over a full tile whether or
                    // not the projectile flies a Dynasty trajectory, so a shell splashes as far
                    // as a rocket does. The special paths keep their own per-bullet radius.
                    const auto distance = ordinaryGroundBlast ? OrdinaryDamagePolicy::distance(centerPoint, realPos)
                                                              : blastDistance(centerPoint);
                    const bool withinBlast = ordinaryGroundBlast
                        ? OrdinaryDamagePolicy::withinBlast(distance)
                        : (dynastyBlast ? distance < damageRadius : distance <= damageRadius);

                    if(withinBlast) {
                        // MULTIPLAYER-SAFE: Track rocket hits on ornithopters (before damage)
                        const bool isOrni = (pUnit->getItemID() == Unit_Ornithopter);
                        const FixPoint healthBefore = isOrni || InfantryBalance::deathObserver ? pUnit->getHealth() : 0;
                        
                        if(bulletID == Bullet_DRocket) {
                            // Same shared eligibility list and chance as the air branch.
                            if(RazorMissionRules::gasCanConvert(*pUnit)) {
                                if(currentGame->randomGen.randFixPoint() < RazorMissionRules::gasChance(*pUnit)) {
                                    pUnit->deviate(damagerOwner, provenance.known() ? provenance.sourceObjectID : damagerID, captureOrigin);
                                }
                            }
                        } else if(bulletID == Bullet_Sonic || bulletID == Bullet_SonicTrike) {
                            const int scaledDamage = RazorMissionRules::scaleUnitDamage(lround(damage), bulletID, damageSourceItemID, *pUnit);
                            pUnit->handleDamage(scaledDamage, damagerID, damagerOwner, provenance);
                        } else if(bulletID == Bullet_Flame) {
                            auto scaledDamage = lround(damage) >> (distance/16 + 1);
                            if(pUnit->isInfantry()) {
                                scaledDamage = std::max<int>(lround(damage), scaledDamage * 2);
                            }
                            scaledDamage = RazorMissionRules::scaleUnitDamage(scaledDamage, bulletID, damageSourceItemID, *pUnit);
                            pUnit->handleDamage(scaledDamage, damagerID, damagerOwner, provenance);
                        } else if(ordinaryGroundBlast) {
                            const auto baseScaled = OrdinaryDamagePolicy::damageAt(
                                ordinaryDamageMode, bulletID, ordinarySourceItemID, lround(damage), distance);
                            const auto scaledDamage = RazorMissionRules::scaleUnitDamage(baseScaled, bulletID, damageSourceItemID, *pUnit, openSand);
                            pUnit->handleDamage(scaledDamage, damagerID, damagerOwner, provenance);
                        } else if(bulletID == Bullet_Bomb && damageRadius > TILESIZE/2) {
                            // The city airplane's heavy bomb: full damage within half a tile, halved
                            // for every half tile beyond (CityAircraft::stickUnitDamage).
                            pUnit->handleDamage(DuneCity::CityAircraft::stickUnitDamage(lround(damage), distance, TILESIZE),
                                                damagerID, damagerOwner, provenance);
                        } else {
                            const auto baseScaled = lround(damage) >> (distance/(TILESIZE/4) + (dynastyBlast ? 0 : 1));
                            const auto scaledDamage = RazorMissionRules::scaleUnitDamage(baseScaled, bulletID, damageSourceItemID, *pUnit, openSand);
                            pUnit->handleDamage(scaledDamage, damagerID, damagerOwner, provenance);
                        }
                        if(InfantryBalance::deathObserver && healthBefore > 0 && pUnit->getHealth() <= 0)
                            InfantryBalance::deathObserver(pUnit->getObjectID(), pUnit->getOwner()->getHouseID(), pUnit->getItemID(),
                                pUnit->getObjectID() == InfantryBalance::impactTarget
                                    ? InfantryBalance::DeathCause::Shot : InfantryBalance::DeathCause::Splash);
                        
                        // MULTIPLAYER-SAFE: Track rocket hits/kills on ornithopters (after damage)
                        if(isOrni && healthBefore > 0) {
                            if(bulletID == Bullet_TurretRocket) {
                                currentGame->combatStats.turretRocketsHitOrni++;
                                if(pUnit->getHealth() <= 0) {
                                    currentGame->combatStats.turretRocketsKillOrni++;
                                }
                            } else if(bulletID == Bullet_Rocket || bulletID == Bullet_DRocket) {
                                currentGame->combatStats.launcherRocketsHitOrni++;
                                if(pUnit->getHealth() <= 0) {
                                    currentGame->combatStats.launcherRocketsKillOrni++;
                                }
                            }
                        }
                    }
                }
            }

            const auto pTile = currentGameMap->getTile_internal(location.x, location.y);

            // Tank shells clear a slab everywhere, but leave craters in open ground only in the Mega Drive hacks.
            const bool razorRules = currentGame->usesRazorUnitRules();
            const bool tankShell = bulletID == Bullet_ShellMedium || bulletID == Bullet_ShellLarge || bulletID == Bullet_ShellTurret;
            if(affectTerrain && pTile
                && ((bulletID == Bullet_Rocket) || (bulletID == Bullet_TurretRocket) || (bulletID == Bullet_SmallRocket) || (bulletID == Bullet_LargeRocket) || (bulletID == Bullet_Flame) || (bulletID == Bullet_Bomb)
                    || (tankShell && (razorRules || pTile->getType() == Terrain_Slab)))
                && (!pTile->hasAGroundObject() || !pTile->getGroundObject()->isAStructure()) )
            {
                const auto type = pTile->getType();
                const bool smallCrater = bulletID == Bullet_SmallRocket || tankShell;

                if(razorRules) {
                    // An Ornithopter's rockets leave none.
                    if(damageSourceItemID == NONE_ID || !isOrnithopterUnit(damageSourceItemID)) leaveCrater(location);
                } else if(((type == Terrain_Rock) && (pTile->getTerrainTile() == Tile::TerrainTile_RockFull)) || (type == Terrain_Slab)) {
                    if(type == Terrain_Slab) {
                        pTile->setType(Terrain_Rock);
                        pTile->setDestroyedStructureTile(Destroyed1x1Structure);
                        pTile->setOwner(NONE_ID);
                    }

                    pTile->addDamage(Tile::Terrain_RockDamage, smallCrater ? Tile::RockDamage1 : Tile::RockDamage2, realPos);

                } else if((type == Terrain_Sand) || pTile->isSpice()) {
                    const auto damage_tile = smallCrater
                        ? currentGame->randomGen.rand(Tile::SandDamage1, Tile::SandDamage2)
                        : currentGame->randomGen.rand(Tile::SandDamage3, Tile::SandDamage4);

                    pTile->addDamage(Tile::Terrain_SandDamage, damage_tile, realPos);
                }
            }

            // Roads are tile flags, not structures — destroy them on sufficient impact.
            if (affectTerrain && pTile && pTile->isRoad() && damage >= 10) {
                pTile->setRoad(false);
                pTile->setDestroyedStructureTile(Destroyed1x1Structure);
            }
        }
    }

    if (affectTerrain && (bulletID != Bullet_Sonic) && (bulletID != Bullet_SonicTrike) && (bulletID != Bullet_Sandworm)) {
        const auto tile = getTile_internal(location.x, location.y);

        if (tile && tile->isSpiceBloom()) {
            tile->triggerSpiceBloom(damagerOwner);
        }
    }
}

/**
    Check each tile which surrounds the building location to make sure there
    is no building. We want to ensure we don't block units in and have
    traffic lanes for our troops
**/

bool Map::isAStructureGap(int x, int y, int buildingSizeX, int buildingSizeY) const {

    // Spacing rules don't apply for rocket turrets
    if(buildingSizeX == 1){
        return true;
    }

    const auto xMin = x - 1;
    const auto xMax = x + buildingSizeX + 1;
    const auto yMin = y - 1;
    const auto yMax = y + buildingSizeY + 1;

    for(auto i = xMin; i < xMax; i++) {
        for(auto j = yMin; j < yMax; j++) {
            if(!((i == xMin || i == xMax) && (j == yMin || j == yMax))) { //Corners are ok as units can get through

                const auto pTile = getTile_internal(i,j);

                if(pTile && (pTile->hasAStructure() && !pTile->isConcrete())) { // I need some more conditions to make it ignore units

                    return false;
                }
            }
        }
    }

    return true;
}

bool Map::isBuildableRock(int x, int y) const {
    const Tile* tile = getTile_internal(x, y);
    if(!tile || !tile->isRock()) return false;
    if(!ModManager::instance().isMegaDriveContentActive()) return true;
    if(tile->isConcrete()) return true;
    const int meta = getMegaDriveMetatile(x, y, tile->getType());
    if(meta >= 0) {
        switch(ModManager::instance().getMegaDriveHack()) {
            case MegaDriveHack::FullVersion: return FullVersionTerrainRomData::kBuildable[0][meta];
            case MegaDriveHack::TournamentEdition: return TournamentEditionTerrainRomData::kBuildable[0][meta];
            case MegaDriveHack::Original: return SegaOriginalTerrainRomData::kBuildable[0][meta];
            default: return RazorTerrainRomData::kBuildable[megaDriveMetatileSheet][meta];
        }
    }
    // A generated rock edge has sand in it, unlike the whole interior tile.
    return tile->getType() == Terrain_Rock && tile->getTerrainTile() == Tile::TerrainTile_RockFull;
}

bool Map::okayToPlaceStructure(int x, int y, int buildingSizeX, int buildingSizeY, bool tilesRequired, const House* pHouse, bool bIgnoreUnits) const {
    bool withinBuildRange = false;

    for(auto i = x; i < x + buildingSizeX; i++) {
        for(auto j = y; j < y + buildingSizeY; j++) {

            const auto pTile = getTile_internal(i,j);

            if (!pTile)
                return false;

            // Block placement on city zone tiles (residential/commercial/industrial).
            // Road tiles are allowed — the road flag will be cleared on placement.
            if(pTile->hasCityZone()) {
                return false;
            }

            if(!isBuildableRock(i, j) || (tilesRequired && !pTile->hasPreparedFoundation())
               || pTile->hasAStructure() || (!bIgnoreUnits && pTile->isBlocked())) {
                return false;
            }

            // isWithinBuildRange is a pure predicate and the flag is an OR over
            // the footprint, so once it is set the remaining probes cannot
            // change the answer. Every per-tile validity check above still runs.
            if(!withinBuildRange && ((pHouse == nullptr) || isWithinBuildRange(i, j, pHouse))) {
                withinBuildRange = true;
            }
        }
    }
    return withinBuildRange;
}

bool Map::okayToPlaceStructure(int x, int y, int buildingSizeX, int buildingSizeY, bool tilesRequired, const House* pHouse, bool bIgnoreUnits, int itemID) const {
    if (itemID == Structure_Road && pHouse && pHouse->isAI()
        && RefineryPlacement::sandFrontageAt(*this, x, y)) return false;
    if(!DuneCity::isCityOnlyStructure(itemID)) {
        return okayToPlaceStructure(x, y, buildingSizeX, buildingSizeY, tilesRequired, pHouse, bIgnoreUnits);
    }

    bool withinBuildRange = false;
    const bool zoneStructure = DuneCity::isCityZoneStructure(itemID);
    int anchoredTiles = 0;

    for(auto i = x; i < x + buildingSizeX; i++) {
        for(auto j = y; j < y + buildingSizeY; j++) {
            const auto pTile = getTile_internal(i, j);

            if(!pTile)
                return false;

            // DuneCity structures cannot overlap existing city zones.
            if(pTile->hasCityZone()) {
                return false;
            }

            // Zones may spill onto sand as long as one tile anchors on rock or
            // slab; other city-only structures keep the Dune substrate rule.
            // Spice, blooms and mountains stay out of every city placement.
            const uint32_t terrain = pTile->getType();
            const bool terrainOk = zoneStructure
                ? DuneCity::isCityZoneTerrain(terrain)
                : DuneCity::isCityBuildableTerrain(terrain);
            if(!terrainOk || (!bIgnoreUnits && pTile->isBlocked())) {
                return false;
            }
            if(DuneCity::isCityBuildableTerrain(terrain)) {
                anchoredTiles++;
            }

            // Same short-circuit as the ordinary overload: the terrain gate and
            // the anchor count above still run for every footprint tile.
            if(!withinBuildRange && ((pHouse == nullptr) || isWithinBuildRange(i, j, pHouse))) {
                withinBuildRange = true;
            }
        }
    }
    if(zoneStructure && anchoredTiles == 0) {
        return false;
    }
    return withinBuildRange;
}

bool Map::isWithinBuildRange(int x, int y, const House* pHouse) const {
    const int range = BUILDRANGE + (pHouse->hasRadarResearch(radar::BaseExpansion) ? 2 : 0);
    for(auto i = x - range; i <= x + range; ++i) {
        for(auto j = y - range; j <= y + range; ++j) {
            const auto tile = getTile_internal(i, j);

            if(tile && (DuneCity::isConstructionAnchor(tile->getOwner(), pHouse->getHouseID())
                        || currentGame->canBuildOnAlliedLand(pHouse, tile->getOwner())))
                return true;
        }
    }

    return false;
}

/**
    This method figures out the direction of tile pos relative to tile source.
    \param  source  the starting point
    \param  pos     the destination
    \return one of RIGHT, RIGHTUP, UP, LEFTUP, LEFT, LEFTDOWN, DOWN, RIGHTDOWN or INVALID
*/
int Map::getPosAngle(const Coord& source, const Coord& pos) {
    if(pos.x > source.x) {
        if(pos.y > source.y) {
            return RIGHTDOWN;
        } else if(pos.y < source.y) {
            return RIGHTUP;
        } else {
            return RIGHT;
        }
    } else if(pos.x < source.x) {
        if(pos.y > source.y) {
            return LEFTDOWN;
        } else if(pos.y < source.y) {
            return LEFTUP;
        } else {
            return LEFT;
        }
    } else {
        if(pos.y > source.y) {
            return DOWN;
        } else if(pos.y < source.y) {
            return UP;
        } else {
            return INVALID;
        }
    }
}

/**
    This method calculates the coordinate of one of the neighbor tiles of source
    \param  angle   one of RIGHT, RIGHTUP, UP, LEFTUP, LEFT, LEFTDOWN, DOWN, RIGHTDOWN
    \param  source  the tile to calculate neighbor tiles from
*/
Coord Map::getMapPos(int angle, const Coord& source) {
    switch (angle)
    {
        case (RIGHT):       return Coord(source.x + 1 , source.y);       break;
        case (RIGHTUP):     return Coord(source.x + 1 , source.y - 1);   break;
        case (UP):          return Coord(source.x     , source.y - 1);   break;
        case (LEFTUP):      return Coord(source.x - 1 , source.y - 1);   break;
        case (LEFT):        return Coord(source.x - 1 , source.y);       break;
        case (LEFTDOWN):    return Coord(source.x - 1 , source.y + 1);   break;
        case (DOWN):        return Coord(source.x     , source.y + 1);   break;
        case (RIGHTDOWN):   return Coord(source.x + 1 , source.y + 1);   break;
        default:            return Coord(source.x     , source.y);       break;
    }
}

//building size is num squares
Coord Map::findDeploySpot(UnitBase* pUnit, const Coord& origin, Random& randomGen, const Coord& gatherPoint, const Coord& buildingSize) const {
    auto closestDistance = FixPt_MAX;
    Coord       closestPoint;
    Coord       bloomFallback = Coord::Invalid();
    auto bloomDistance = FixPt_MAX;
    auto bloomDepth = -1;

    auto found = false;
    auto foundClosest = false;

    auto counter = 0;
    auto depth = 0;

    if(pUnit->isAFlyingUnit()) {
        return origin;
    }

    auto ranX = origin.x;
    auto ranY = origin.y;

    do {
        const auto edge = randomGen.rand(0, 3);
        switch(edge) {
            case 0: //right edge
                ranX = origin.x + buildingSize.x + depth;
                ranY = randomGen.rand(origin.y - depth, origin.y + buildingSize.y + depth);
                break;
            case 1: //top edge
                ranX = randomGen.rand(origin.x - depth, origin.x + buildingSize.x + depth);
                ranY = origin.y - depth - ((buildingSize.y == 0) ? 0 : 1);
                break;
            case 2: //left edge
                ranX = origin.x - depth - ((buildingSize.x == 0) ? 0 : 1);
                ranY = randomGen.rand(origin.y - depth, origin.y + buildingSize.y + depth);
                break;
            case 3: //bottom edge
                ranX = randomGen.rand(origin.x - depth, origin.x + buildingSize.x + depth);
                ranY = origin.y + buildingSize.y + depth;
                break;
            default:
                break;
        }

        auto bOK2Deploy = pUnit->canPass(ranX, ranY);

        if (bOK2Deploy && pUnit->isTracked()) {
            const auto tile = getTile_internal(ranX, ranY);

            if (tile && tile->hasInfantry()) {
                // we do not deploy on enemy infantry
                bOK2Deploy = false;
            }
        }

        if(bOK2Deploy && !isSandwormUnit(pUnit->getItemID())
           && getTile_internal(ranX, ranY)->isSpiceBloom()) {
            // Keep the old first-ring choice as a last resort, but continue the
            // existing search for a safe tile. Special (bonus) blooms are not lethal.
            const Coord candidate(ranX, ranY);
            if(bloomDepth < 0 || (bloomDepth == depth && gatherPoint.isValid()
                                 && blockDistance(candidate, gatherPoint) < bloomDistance)) {
                bloomFallback = candidate;
                bloomDistance = gatherPoint.isValid() ? blockDistance(candidate, gatherPoint) : FixPt_MAX;
                bloomDepth = depth;
            }
            bOK2Deploy = false;
        }

        if(bOK2Deploy) {
            if(gatherPoint.isInvalid()) {
                closestPoint.x = ranX;
                closestPoint.y = ranY;
                found = true;
            } else {
                const auto temp = Coord(ranX, ranY);
                if(blockDistance(temp, gatherPoint) < closestDistance) {
                    closestDistance = blockDistance(temp, gatherPoint);
                    closestPoint.x = ranX;
                    closestPoint.y = ranY;
                    foundClosest = true;
                }
            }
        }

        if(counter++ >= 100) {
            //if hasn't found a spot on tempObject layer in 100 tries, goto next

            counter = 0;
            if(++depth > (std::max(currentGameMap->getSizeX(), currentGameMap->getSizeY()))) {
                closestPoint = bloomFallback;
                found = true;
                if(closestPoint.isInvalid()) {
                    SDL_Log("Warning: Cannot find deploy position because the map is full!");
                }
            }
        }
    } while (!found && (!foundClosest || (counter > 0)));

    return closestPoint;
}

/**
    This method finds the tile which is at a map border and is at minimal distance to the structure
    specified by origin and buildingsSize. This method is especcially useful for Carryalls and Frigates
    that have to enter the map to deliver units.
    \param origin           the position of the structure in map coordinates
    \param buildingSize    the number of tiles occupied by the building (e.g. 3x2 for refinery)
*/
Coord Map::findClosestEdgePoint(const Coord& origin, const Coord& buildingSize) const {
    auto closestDistance = INT_MAX;
    Coord closestPoint;

    if(origin.x < (sizeX - (origin.x + buildingSize.x))) {
        closestPoint.x = 0;
        closestDistance = origin.x;
    } else {
        closestPoint.x = sizeX - 1;
        closestDistance = sizeX - (origin.x + buildingSize.x);
    }
    closestPoint.y = origin.y;

    if(origin.y < closestDistance) {
        closestPoint.x = origin.x;
        closestPoint.y = 0;
        closestDistance = origin.y;
    }

    if((sizeY - (origin.y + buildingSize.y)) < closestDistance) {
        closestPoint.x = origin.x;
        closestPoint.y = sizeY - 1;
        // closestDistance = origin.y;  //< Not needed anymore
    }

    return closestPoint;
}


void Map::removeObjectFromMap(Uint32 objectID) {
    // Tiles outside objectTiles hold no object, so unassignObject() would leave
    // them unchanged; the remaining tiles are visited in the same index order.
    if (this != currentGameMap || objectTilesUntrackedMark != untrackedObjectAssignments) {
        for (auto& tile : tiles)
            tile.unassignObject(objectID);
        if (this == currentGameMap) rebuildObjectTiles();
        return;
    }
    for (size_t word = 0; word < objectTiles.size(); ++word) {
        // A copy: unassignObject() clears the bits of tiles it empties.
        Uint64 bits = objectTiles[word];
        for (size_t bit = 0; bits != 0; ++bit, bits >>= 1)
            if (bits & 1) tiles[word * 64 + bit].unassignObject(objectID);
    }
}

/// A selection box round combat units leaves out the harvesters and MCVs among them; a box round only those takes them.
static void leaveWorkersOutOfBox(const std::set<Uint32>& selectedBefore, ObjectBase*& lastSelectedObject) {
    const auto isWorker = [](const ObjectBase* object) {
        return isHarvesterLikeUnit(object->getItemID()) || object->getItemID() == Unit_MCV;
    };
    const auto& objects = currentGame->getObjectManager();
    auto& selection = currentGame->getSelectedList();
    ObjectBase* fighter = nullptr;
    for(const Uint32 id : selection) {
        ObjectBase* object = objects.getObject(id);
        if(object != nullptr && object->isAUnit() && object->canAttack() && !isWorker(object)) fighter = object;
    }
    if(fighter == nullptr) return;
    for(auto it = selection.begin(); it != selection.end();) {
        ObjectBase* object = objects.getObject(*it);
        if(object == nullptr || !isWorker(object) || selectedBefore.count(*it) != 0) {
            ++it;
            continue;
        }
        object->setSelected(false);
        it = selection.erase(it);
        currentGame->selectionChanged();
        if(lastSelectedObject == object) lastSelectedObject = fighter;
    }
}

void Map::selectObjects(const House* pHouse, int x1, int y1, int x2, int y2, int realX, int realY, bool objectARGMode) {

    ObjectBase *lastCheckedObject = nullptr;
    ObjectBase *lastSelectedObject = nullptr;

    // An observer sees the whole map, so it must also be able to click on it. Without this the
    // view house's exploration would decide what is inspectable, which is neither its own
    // information nor the observer's. Reading exploration here never writes it, and selection
    // confers no control: Game::setCursorMode and the order paths refuse an observer, and the
    // detached view identity holds a controller id no command can be authorized against.
    const bool observing = currentGame->isObserving();

    // What a Shift box adds to stays selected, whatever it is.
    const std::set<Uint32> selectedBefore = objectARGMode ? currentGame->getSelectedList() : std::set<Uint32>();

    //if selection rectangle is checking only one tile and has shift selected we want to add/ remove that unit from the selected group of units
    if(!objectARGMode) {
        currentGame->unselectAll(currentGame->getSelectedList());
        currentGame->getSelectedList().clear();
        currentGame->selectionChanged();
    }

    if((x1 == x2) && (y1 == y2)) {
        const auto tile_center = getTile_internal(x1, y1);

        if (!tile_center)
            return;

        if(debug || observing || (pHouse && tile_center->isExploredByTeam(pHouse->getTeamID()))) {
            lastCheckedObject = tile_center->getObjectAt(realX, realY);
        } else {
            lastCheckedObject = nullptr;
        }

        if(lastCheckedObject && (observing || currentGame->canPlayerControlHouse(pHouse, lastCheckedObject->getOwner()))) {
            // Buildings have a single-object sidebar. Shift must not combine a
            // building with troops (or another building) into a troop command panel.
            if (lastCheckedObject->isAStructure()) {
                currentGame->unselectAll(currentGame->getSelectedList());
                currentGame->getSelectedList().clear();
                currentGame->selectionChanged();
            } else if (objectARGMode) {
                auto& selection = currentGame->getSelectedList();
                for (auto it = selection.begin(); it != selection.end();) {
                    auto* selected = currentGame->getObjectManager().getObject(*it);
                    if (selected && selected->isAStructure()) {
                        selected->setSelected(false);
                        it = selection.erase(it);
                        currentGame->selectionChanged();
                    } else ++it;
                }
            }
            if((lastCheckedObject == lastSinglySelectedObject) && ( !lastCheckedObject->isAStructure())) {
                for(auto i = screenborder->getTopLeftTile().x; i <= screenborder->getBottomRightTile().x; i++) {
                    for(auto j = screenborder->getTopLeftTile().y; j <= screenborder->getBottomRightTile().y; j++) {
                        const auto tile = getTile_internal(i, j);

                        if (tile && tile->hasAnObject()) {
                            tile->selectAllPlayersUnitsOfType(observing ? lastSinglySelectedObject->getOwner()->getHouseID() : pHouse->getHouseID(), lastSinglySelectedObject->getItemID(), &lastCheckedObject, &lastSelectedObject);
                        }
                    }
                }
                lastSinglySelectedObject = nullptr;

            } else if(!lastCheckedObject->isSelected()) {

                lastCheckedObject->setSelected(true);
                currentGame->getSelectedList().insert(lastCheckedObject->getObjectID());
                currentGame->selectionChanged();
                lastSelectedObject = lastCheckedObject;
                lastSinglySelectedObject = lastSelectedObject;

            } else if(objectARGMode) {
                //holding down shift, unselect this unit
                lastCheckedObject->setSelected(false);
                currentGame->getSelectedList().erase(lastCheckedObject->getObjectID());
                currentGame->selectionChanged();
            }

        } else {
            lastSinglySelectedObject = nullptr;
        }

    } else {
        lastSinglySelectedObject = nullptr;
        for(auto i = std::min(x1, x2); i <= std::max(x1, x2); i++) {
            for(auto j = std::min(y1, y2); j <= std::max(y1, y2); j++) {
                const auto tile = getTile_internal(i, j);

                const bool visibleHere = observing
                    || (pHouse && tile && tile->isExploredByTeam(pHouse->getTeamID())
                        && !tile->isFoggedByTeam(pHouse->getTeamID()));
                if (tile && tile->hasAnObject() && visibleHere) {
                    tile->selectAllPlayersUnits(pHouse ? pHouse->getHouseID() : -1, &lastCheckedObject, &lastSelectedObject);
                }
            }
        }
        if(!observing) leaveWorkersOutOfBox(selectedBefore, lastSelectedObject);
    }

    //select an enemy unit if none of your units found
    if(currentGame->getSelectedList().empty() && (lastCheckedObject != nullptr) && !lastCheckedObject->isSelected()) {
        lastCheckedObject->setSelected(true);
        lastSelectedObject = lastCheckedObject;
        currentGame->getSelectedList().insert(lastCheckedObject->getObjectID());
        currentGame->selectionChanged();
    } else if (lastSelectedObject != nullptr && !observing) {
        lastSelectedObject->playSelectSound();  //we only want one unit responding
    }
}


bool Map::findSpice(Coord& destination, const Coord& origin) const {

    const auto tile_origin = getTile_internal(origin.x, origin.y);

    const auto harvestable = [](const Tile* tile) {
        return tile && tile->hasSpice()
            && (!ModManager::instance().isMegaDriveContentActive()
                || RazorMovement::canEnter(Unit_Harvester, static_cast<TERRAINTYPE>(tile->getType())));
    };
    if (harvestable(tile_origin)) {
        destination = origin;
        return true;
    }

    auto counter = 0;
    auto depth = 1;

    while(true) {
        auto ranX = 0;
        auto ranY = 0;
        do {
            ranX = currentGame->randomGen.rand(origin.x-depth, origin.x + depth);
            ranY = currentGame->randomGen.rand(origin.y-depth, origin.y + depth);
        } while(((ranX >= (origin.x+1 - depth)) && (ranX < (origin.x + depth))) && ((ranY >= (origin.y+1 - depth)) && (ranY < (origin.y + depth))));

        const auto tile = getTile_internal(ranX, ranY);

        if (harvestable(tile) && !tile->hasAGroundObject()) {
            destination.x = ranX;
            destination.y = ranY;
            return true;
        }

        counter++;
        if(counter >= 100) {
            //if hasn't found a spot on tempObject layer in 100 tries, goto next
            counter = 0;
            depth++;
        }

        if(depth > std::max(sizeX, sizeY)) {
            return false;   //there is possibly no spice left anywhere on map
        }
    }
}

/**
    This method fixes surounding thick spice tiles after spice gone to make things look smooth.
    \param coord    the coordinate where spice was removed from
*/
void Map::spiceRemoved(const Coord& coord) {

    auto pCenterTile = getTile_internal(coord.x , coord.y);

    if(!pCenterTile || pCenterTile->getType() != Terrain_Sand) return;

    //thickspice tiles can't handle non-(thick)spice tiles next to them, if this happens after changes, make it non thick
    for(auto i = coord.x-1; i <= coord.x+1; i++) {
        for(auto j = coord.y-1; j <= coord.y+1; j++) {
            if ((i != coord.x) && (j != coord.y)) {
                // skip diagonal
                continue;
            }

            auto pTile = getTile_internal(i, j);

            if (pTile && pTile->isThickSpice()) {
                //only check tile right, up, left and down of this one
                if(pTile->getType() == Terrain_ThickGreenSpice) {
                    pTile->setType(Terrain_GreenSpice);
                } else if(pTile->getType() == Terrain_ThickRedSpice) {
                    pTile->setType(Terrain_RedSpice);
                } else if(pTile->getType() == Terrain_ThickPaleLilacSpice) {
                    pTile->setType(Terrain_PaleLilacSpice);
                } else if(pTile->getType() == Terrain_ThickWhiteSpice) {
                    pTile->setType(Terrain_WhiteSpice);
                } else {
                    pTile->setType(Terrain_Spice);
                }
            }
        }
    }
}

void Map::viewMap(int houseID, const Coord& location, const int maxViewRange) {

//makes map viewable in an area like as shown below
//
//                    *
//                  *****
//                  *****
//                 ***T***
//                  *****
//                  *****
//                    *

    const auto cycle_count = currentGame->getGameCycleCount();

    const auto startY = std::max(0, location.y - maxViewRange);
    const auto endY = std::min(sizeY-1, location.y + maxViewRange);
    const auto startX = std::max(0, location.x - maxViewRange);
    const auto endX = std::min(sizeX - 1, location.x + maxViewRange);

    Coord coord;

    for (coord.x = startX; coord.x <= endX; coord.x++) {
        for(coord.y = startY; coord.y <= endY; coord.y++) {
            const auto distance = maxViewRange <= 1 ? maximumDistance(location, coord) : blockDistanceApprox(location, coord);
            if(distance > maxViewRange) {
                continue;
            }

            const auto tile = getTile_internal(coord.x, coord.y);

            if (!tile) {
                continue;
            }

            tile->setExplored(houseID, cycle_count);
        }
    }
}

/**
    Creates a spice field of the given radius at the given location.
    \param  location            the location in tile coordinates
    \param  radius              the radius in tiles (0 = only one tile is filled)
    \param  centerIsThickSpice  if set the center is filled with thick spice
*/
std::pair<int, int> Map::chooseGeneratedSpiceTerrain(int thinSpiceTerrain, int thickSpiceTerrain) const {
    if(currentGame == nullptr
       || thinSpiceTerrain != Terrain_Spice
       || thickSpiceTerrain != Terrain_ThickSpice
       || !ModManager::instance().isTornieFamilyContentActive()) {
        return std::make_pair(thinSpiceTerrain, thickSpiceTerrain);
    }

    return generatedSpiceTerrainForRoll(currentGame->randomGen.rand(0, 99), activeSpiceVariantMask());
}

void Map::createSpiceField(Coord location, int radius, bool centerIsThickSpice, int thinSpiceTerrain, int thickSpiceTerrain) const {
    Coord offset;
    for(offset.x = -radius; offset.x <= radius; offset.x++) {
        for(offset.y = -radius; offset.y <= radius; offset.y++) {
            const auto coord = location + offset;

            const auto pTile = currentGameMap->getTile_internal(coord.x, coord.y);

            if (!pTile)
                continue;

            if(pTile->isSand() && (distanceFrom(location, coord) <= radius)) {
                if(centerIsThickSpice && (offset.x == 0) && (offset.y == 0)) {
                    pTile->setType(thickSpiceTerrain);
                } else {
                    pTile->setType(thinSpiceTerrain);
                }
            }
        }
    }
}
