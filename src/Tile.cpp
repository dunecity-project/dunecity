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

#include <Tile.h>
#include <mod/ModManager.h>
#include <Achievements/AchievementEvents.h>
#include <InfantryBalance.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>
#include <misc/MegaDriveGraphics.h>
#include <misc/DrawingRectHelper.h>

#include <sand.h>
#include <Game.h>
#include <dunecity/CitySimulation.h>
#include <dunecity/CityTrafficView.h>
#include <dunecity/StructureTerrainPolicy.h>
#include <Map.h>
#include <House.h>
#include <players/AIDecisionLog.h>
#include <SoundPlayer.h>
#include <ScreenBorder.h>
#include <Explosion.h>

#include <structures/StructureBase.h>
#include <units/InfantryBase.h>
#include <units/AirUnit.h>

#include <cmath>
#include <utility>
#include <vector>

#define FOGTIME MILLI2CYCLES(10 * 1000)

namespace {

// A tile lists an object once. A unit stepping onto its own tile (an infantry sub-position
// change) is assigned there again; a second entry made one destroy() free the node that
// squash() was about to visit.
void appendOccupant(std::forward_list<Uint32>& occupants, Uint32 id) {
    auto tail = occupants.before_begin();
    for (auto it = occupants.begin(); it != occupants.end(); ++it) {
        if (*it == id) return;
        tail = it;
    }
    occupants.insert_after(tail, id);
}

std::forward_list<Uint32> readOccupants(InputStream& stream) {
    std::forward_list<Uint32> occupants;
    const Uint32 count = stream.readUint32();
    stream.requireReadableElements(count, sizeof(Uint32));
    auto tail = occupants.before_begin();
    for (Uint32 i = 0; i < count; ++i) tail = occupants.insert_after(tail, stream.readUint32());
    return occupants;
}

void writeOccupants(OutputStream& stream, const std::forward_list<Uint32>& occupants) {
    stream.writeUint32(static_cast<Uint32>(std::distance(occupants.begin(), occupants.end())));
    for (Uint32 id : occupants) stream.writeUint32(id);
}

bool isThinSpiceTerrain(int terrainType) noexcept {
    return terrainType == Terrain_Spice
        || terrainType == Terrain_GreenSpice
        || terrainType == Terrain_RedSpice
        || terrainType == Terrain_PaleLilacSpice
        || terrainType == Terrain_WhiteSpice;
}

bool isThickSpiceTerrain(int terrainType) noexcept {
    return terrainType == Terrain_ThickSpice
        || terrainType == Terrain_ThickGreenSpice
        || terrainType == Terrain_ThickRedSpice
        || terrainType == Terrain_ThickPaleLilacSpice
        || terrainType == Terrain_ThickWhiteSpice;
}

bool isSpiceTerrain(int terrainType) noexcept {
    return isThinSpiceTerrain(terrainType) || isThickSpiceTerrain(terrainType);
}

int getThinSpiceTerrain(int terrainType) noexcept {
    switch(terrainType) {
        case Terrain_GreenSpice:
        case Terrain_ThickGreenSpice:
        case Terrain_GreenSpiceBloom: return Terrain_GreenSpice;
        case Terrain_RedSpice:
        case Terrain_ThickRedSpice:
        case Terrain_RedSpiceBloom: return Terrain_RedSpice;
        case Terrain_PaleLilacSpice:
        case Terrain_ThickPaleLilacSpice:
        case Terrain_PaleLilacSpiceBloom: return Terrain_PaleLilacSpice;
        case Terrain_WhiteSpice:
        case Terrain_ThickWhiteSpice:
        case Terrain_WhiteSpiceBloom: return Terrain_WhiteSpice;
        default: return Terrain_Spice;
    }
}

int getThickSpiceTerrain(int terrainType) noexcept {
    switch(terrainType) {
        case Terrain_GreenSpice:
        case Terrain_ThickGreenSpice:
        case Terrain_GreenSpiceBloom: return Terrain_ThickGreenSpice;
        case Terrain_RedSpice:
        case Terrain_ThickRedSpice:
        case Terrain_RedSpiceBloom: return Terrain_ThickRedSpice;
        case Terrain_PaleLilacSpice:
        case Terrain_ThickPaleLilacSpice:
        case Terrain_PaleLilacSpiceBloom: return Terrain_ThickPaleLilacSpice;
        case Terrain_WhiteSpice:
        case Terrain_ThickWhiteSpice:
        case Terrain_WhiteSpiceBloom: return Terrain_ThickWhiteSpice;
        default: return Terrain_ThickSpice;
    }
}

bool isSameSpiceFamily(int terrainType, int familyType) noexcept {
    return isSpiceTerrain(terrainType) && getThinSpiceTerrain(terrainType) == getThinSpiceTerrain(familyType);
}

unsigned int getTerrainObjPic(int terrainType) noexcept {
    switch(terrainType) {
        case Terrain_GreenSpice:
        case Terrain_ThickGreenSpice:
        case Terrain_GreenSpiceBloom:
            return ObjPic_Terrain_GreenSpice;
        case Terrain_RedSpice:
        case Terrain_ThickRedSpice:
        case Terrain_RedSpiceBloom:
            return ObjPic_Terrain_RedSpice;
        case Terrain_PaleLilacSpice:
        case Terrain_ThickPaleLilacSpice:
        case Terrain_PaleLilacSpiceBloom:
            return ObjPic_Terrain_PaleLilacSpice;
        case Terrain_WhiteSpice:
        case Terrain_ThickWhiteSpice:
        case Terrain_WhiteSpiceBloom:
            return ObjPic_Terrain_WhiteSpice;
        default:
            return ObjPic_Terrain;
    }
}

// Tile ownership revisions (Tile::ownerRevision): one counter per house, bumped by every
// setOwner() to or from it, and an epoch bumped by every tile constructed or loaded.
Uint32 ownerRevisions[NUM_HOUSES] = {};
Uint32 ownerEpoch = 0;

void bumpOwnerRevision(int houseID) noexcept {
    if (houseID >= 0 && houseID < NUM_HOUSES) ++ownerRevisions[houseID];
}

} // namespace

Uint64 Tile::ownerRevision(int houseID) noexcept {
    const Uint32 revision = houseID >= 0 && houseID < NUM_HOUSES ? ownerRevisions[houseID] : 0;
    return (static_cast<Uint64>(ownerEpoch) << 32) | revision;
}

void Tile::setOwner(int newOwner) noexcept {
    if (newOwner != owner) {
        bumpOwnerRevision(owner);
        bumpOwnerRevision(newOwner);
    }
    owner = newOwner;
}

Tile::Tile() {
    ++ownerEpoch;
    type = Terrain_Sand;

    for (auto i = 0; i < NUM_HOUSES; i++) {
        explored[i] = currentGame->getGameInitSettings().getGameOptions().startWithExploredMap;
        lastAccess[i] = 0;
    }

    fogColor = COLOR_BLACK;

    owner = INVALID;
    sandRegion = NONE_ID;

    spice = 0;

    sprite = pGFXManager->getObjPic(ObjPic_Terrain);

    for (auto& time : tracksCreationTime) {
        time = 0;
    }

    location.x = 0;
    location.y = 0;

    destroyedStructureTile = DestroyedStructure_None;
}


Tile::~Tile() = default;

void Tile::load(InputStream& stream) {
    ++ownerEpoch;
    type = stream.readUint32();

    stream.readBools(&explored[0], &explored[1], &explored[2], &explored[3], &explored[4], &explored[5], &explored[6], &explored[7]);
    explored[HOUSE_CUSTOM] = (currentGame && currentGame->getLoadedSavegameVersion() >= 9821)
        ? stream.readBool()
        : false;
    const bool nativesSlot = currentGame && currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_NATIVES;
    if(currentGame && currentGame->getLoadedSavegameVersion() >= 9823) {
        explored[HOUSE_WILDSPADE] = stream.readBool();
        explored[HOUSE_KLESHMERSH] = stream.readBool();
        explored[HOUSE_THARPIQUE] = stream.readBool();
    }
    // An older save has no Natives slot: the tile keeps what the constructor gave it.
    if(nativesSlot) explored[HOUSE_NATIVES] = stream.readBool();

    bool bLastAccess[NUM_HOUSES]{};
    stream.readBools(&bLastAccess[0], &bLastAccess[1], &bLastAccess[2], &bLastAccess[3], &bLastAccess[4], &bLastAccess[5], &bLastAccess[6], &bLastAccess[7]);
    if(currentGame && currentGame->getLoadedSavegameVersion() >= 9821) {
        bLastAccess[HOUSE_CUSTOM] = stream.readBool();
    }
    if(currentGame && currentGame->getLoadedSavegameVersion() >= 9823) {
        bLastAccess[HOUSE_WILDSPADE] = stream.readBool();
        bLastAccess[HOUSE_KLESHMERSH] = stream.readBool();
        bLastAccess[HOUSE_THARPIQUE] = stream.readBool();
    }
    if(nativesSlot) bLastAccess[HOUSE_NATIVES] = stream.readBool();

    for (int i = 0; i < NUM_HOUSES; i++) {
        if (bLastAccess[i] == true) {
            lastAccess[i] = stream.readUint32();
        }
    }

    fogColor = stream.readUint32();

    owner = stream.readSint32();
    sandRegion = stream.readUint32();

    spice = stream.readFixPoint();
    Map::noteSpiceChanged(*this);

    bool bHasDamage, bHasDeadUnits, bHasAirUnits, bHasInfantry, bHasUndergroundUnits, bHasNonInfantryGroundObjects;
    stream.readBools(&bHasDamage, &bHasDeadUnits, &bHasAirUnits, &bHasInfantry, &bHasUndergroundUnits, &bHasNonInfantryGroundObjects);

    if (bHasDamage) {
        damage.clear();
        Uint32 numDamage = stream.readUint32();
        damage.reserve(numDamage);
        for (Uint32 i = 0; i < numDamage; i++) {
            DAMAGETYPE newDamage;
            newDamage.damageType = stream.readUint32();
            newDamage.tile = stream.readSint32();
            newDamage.realPos.x = stream.readSint32();
            newDamage.realPos.y = stream.readSint32();

            damage.push_back(newDamage);
        }
    }

    if (bHasDeadUnits) {
        deadUnits.clear();
        Uint32 numDeadUnits = stream.readUint32();
        deadUnits.reserve(numDeadUnits);
        for (Uint32 i = 0; i < numDeadUnits; i++) {
            DEADUNITTYPE newDeadUnit;
            newDeadUnit.type = stream.readUint8();
            newDeadUnit.house = stream.readUint8();
            newDeadUnit.onSand = stream.readBool();
            newDeadUnit.realPos.x = stream.readSint32();
            newDeadUnit.realPos.y = stream.readSint32();
            newDeadUnit.timer = stream.readSint16();

            deadUnits.push_back(newDeadUnit);
        }
    }

    destroyedStructureTile = stream.readSint32();

    bool bTrackCounter[NUM_ANGLES];
    stream.readBools(&bTrackCounter[0], &bTrackCounter[1], &bTrackCounter[2], &bTrackCounter[3], &bTrackCounter[4], &bTrackCounter[5], &bTrackCounter[6], &bTrackCounter[7]);

    for (int i = 0; i < NUM_ANGLES; i++) {
        if (bTrackCounter[i] == true) {
            tracksCreationTime[i] = stream.readUint32();
        }
    }

    if (bHasAirUnits) {
        assignedAirUnitList = readOccupants(stream);
    }

    if (bHasInfantry) {
        assignedInfantryList = readOccupants(stream);
    }

    if (bHasUndergroundUnits) {
        assignedUndergroundUnitList = readOccupants(stream);
    }

    if (bHasNonInfantryGroundObjects) {
        assignedNonInfantryGroundObjectList = readOccupants(stream);
    }

    if (currentGame && currentGame->getLoadedSavegameVersion() >= 9807) {
        cityZoneType_ = static_cast<DuneCity::ZoneType>(stream.readUint8());
        cityZoneDensity_ = stream.readUint8();
        cityTileId_ = stream.readUint16();
        stream.readBools(&cityPowered_, &isRoad_);
    }
}

void Tile::save(OutputStream& stream) const {
    stream.writeUint32(type);

    stream.writeBools(explored[0], explored[1], explored[2], explored[3], explored[4], explored[5], explored[6], explored[7]);
    stream.writeBool(explored[HOUSE_CUSTOM]);
    stream.writeBool(explored[HOUSE_WILDSPADE]);
    stream.writeBool(explored[HOUSE_KLESHMERSH]);
    stream.writeBool(explored[HOUSE_THARPIQUE]);
    stream.writeBool(explored[HOUSE_NATIVES]);

    stream.writeBools((lastAccess[0] != 0), (lastAccess[1] != 0), (lastAccess[2] != 0), (lastAccess[3] != 0), (lastAccess[4] != 0), (lastAccess[5] != 0), (lastAccess[6] != 0), (lastAccess[7] != 0));
    stream.writeBool(lastAccess[HOUSE_CUSTOM] != 0);
    stream.writeBool(lastAccess[HOUSE_WILDSPADE] != 0);
    stream.writeBool(lastAccess[HOUSE_KLESHMERSH] != 0);
    stream.writeBool(lastAccess[HOUSE_THARPIQUE] != 0);
    stream.writeBool(lastAccess[HOUSE_NATIVES] != 0);
    for (int i = 0; i < NUM_HOUSES; ++i) {
        if (lastAccess[i] != 0) {
            stream.writeUint32(lastAccess[i]);
        }
    }

    stream.writeUint32(fogColor);

    stream.writeUint32(owner);
    stream.writeUint32(sandRegion);

    stream.writeFixPoint(spice);

    stream.writeBools(!damage.empty(), !deadUnits.empty(), !assignedAirUnitList.empty(),
        !assignedInfantryList.empty(), !assignedUndergroundUnitList.empty(), !assignedNonInfantryGroundObjectList.empty());

    if (!damage.empty()) {
        stream.writeUint32(damage.size());
        for (const auto& damageItem : damage) {
            stream.writeUint32(damageItem.damageType);
            stream.writeSint32(damageItem.tile);
            stream.writeSint32(damageItem.realPos.x);
            stream.writeSint32(damageItem.realPos.y);
        }
    }

    if (!deadUnits.empty()) {
        stream.writeUint32(deadUnits.size());
        for (const auto& deadUnit : deadUnits) {
            stream.writeUint8(deadUnit.type);
            stream.writeUint8(deadUnit.house);
            stream.writeBool(deadUnit.onSand);
            stream.writeSint32(deadUnit.realPos.x);
            stream.writeSint32(deadUnit.realPos.y);
            stream.writeSint16(deadUnit.timer);
        }
    }

    stream.writeSint32(destroyedStructureTile);

    // clean-up tracksCreationTime to save space in the save game
    Uint32 tracksCreationTimeToSave[NUM_ANGLES];
    for (int i = 0; i < NUM_ANGLES; i++) {
        tracksCreationTimeToSave[i] = (tracksCreationTime[i] + TRACKSTIME < currentGame->getGameCycleCount()) ? 0 : tracksCreationTime[i];
    }

    stream.writeBools((tracksCreationTimeToSave[0] != 0), (tracksCreationTimeToSave[1] != 0), (tracksCreationTimeToSave[2] != 0), (tracksCreationTimeToSave[3] != 0),
        (tracksCreationTimeToSave[4] != 0), (tracksCreationTimeToSave[5] != 0), (tracksCreationTimeToSave[6] != 0), (tracksCreationTimeToSave[7] != 0));
    for (auto i : tracksCreationTimeToSave) {
        if (i != 0) {
            stream.writeUint32(i);
        }
    }

    if (!assignedAirUnitList.empty()) {
        writeOccupants(stream, assignedAirUnitList);
    }

    if (!assignedInfantryList.empty()) {
        writeOccupants(stream, assignedInfantryList);
    }

    if (!assignedUndergroundUnitList.empty()) {
        writeOccupants(stream, assignedUndergroundUnitList);
    }

    if (!assignedNonInfantryGroundObjectList.empty()) {
        writeOccupants(stream, assignedNonInfantryGroundObjectList);
    }

    stream.writeUint8(static_cast<Uint8>(cityZoneType_));
    stream.writeUint8(cityZoneDensity_);
    stream.writeUint16(cityTileId_);
    stream.writeBools(cityPowered_, isRoad_);
}

void Tile::assignAirUnit(Uint32 newObjectID) {
    appendOccupant(assignedAirUnitList, newObjectID);
    Map::noteObjectAssigned(*this);
}

void Tile::assignNonInfantryGroundObject(Uint32 newObjectID) {
    // Traffic must not invalidate every vehicle's cached route. Movement still
    // checks the next tile, and searches refresh occupancy each slice. Structures
    // bump the revision on placement/destruction, mountain changes in setType(),
    // and repaired zone footprints in Game::loadSaveGame().
    appendOccupant(assignedNonInfantryGroundObjectList, newObjectID);
    Map::noteObjectAssigned(*this);
}

bool Tile::infantryNotFull() const noexcept {
    if(assignedInfantryList.empty()) return true;
    const int most = currentGame->infantryPerTile();
    auto it = assignedInfantryList.begin();
    for(int count = 0; count < most; ++count) {
        if(it == assignedInfantryList.end()) return true;
        ++it;
    }
    return false;
}

int Tile::assignInfantry(Uint32 newObjectID, Sint8 currentPosition) {
    Sint8 newPosition = currentPosition;

    if (currentPosition < 0) {
        bool used[NUM_INFANTRY_PER_TILE]{ false };

        for (auto objectID : assignedInfantryList) {
            const auto pInfantry = dynamic_cast<InfantryBase*>(currentGame->getObjectManager().getObject(objectID));
            if (pInfantry == nullptr) {
                continue;
            }

            const auto pos = pInfantry->getTilePosition();
            if ((pos >= 0) && (pos < NUM_INFANTRY_PER_TILE)) {
                used[pos] = true;
            }
        }

        const int most = currentGame->infantryPerTile();
        for (newPosition = 0; newPosition < most; newPosition++) {
            if (used[newPosition] == false) {
                break;
            }
        }

        // Every sub-position taken: a tile with five men still takes more, e.g. a second three-man
        // squad delivered to the same factory spot (BuilderBase::update), and the extra man shares
        // the last one. NUM_INFANTRY_PER_TILE itself indexed one past InfantryBase's offsets.
        newPosition = std::max(static_cast<Sint8>(0), std::min(newPosition, static_cast<Sint8>(most - 1)));
    }

    appendOccupant(assignedInfantryList, newObjectID);
    Map::noteObjectAssigned(*this);
    return newPosition;
}


void Tile::assignUndergroundUnit(Uint32 newObjectID) {
    appendOccupant(assignedUndergroundUnitList, newObjectID);
    Map::noteObjectAssigned(*this);
}

void Tile::refreshTerrainSprite() {
    if(pGFXManager != nullptr) {
        sprite = pGFXManager->getObjPic(ObjPic_Terrain);
    }
}

void Tile::drawEnhancedGround(int terrainTile, bool observing, int localTeam, const SDL_Rect& drawLocation) const {
    // Animated art replaces the enhanced still only while a visible clip is
    // active. The classic terrain below remains the underlying fallback.
    const int topology = terrainTile >= TerrainTile_Rock && terrainTile < TerrainTile_SpiceBloom
        ? (terrainTile - TerrainTile_Rock) % 16 : 15;
    const ObjectBase* groundObject = hasANonInfantryGroundObject() ? getNonInfantryGroundObject() : nullptr;
    const bool animationVisible = screenborder->isTileInsideScreen(location)
        && (observing || !isFoggedByTeam(localTeam))
        && !isRoad_ && destroyedStructureTile == DestroyedStructure_None
        && !(groundObject && groundObject->isAStructure());
    pGFXManager->drawEnhancedTerrain(type, topology, drawLocation,
                                     location.x, location.y, animationVisible);
}

namespace {

void blitMacroCell(SDL_Texture* macroTex, const Coord& location, const SDL_Rect& drawLocation) {
    int mw = 0, mh = 0;
    SDL_QueryTexture(macroTex, nullptr, nullptr, &mw, &mh);
    const int gridX = (mw >= 144 * 4 && (mw % 4) == 0) ? 4 : 3;
    const int gridY = (mh >= 144 * 4 && (mh % 4) == 0) ? 4 : 3;
    const int cellW = std::max(1, mw / gridX);
    const int cellH = std::max(1, mh / gridY);
    const int cx = ((location.x % gridX) + gridX) % gridX;
    const int cy = ((location.y % gridY) + gridY) % gridY;
    SDL_Rect src = { cx * cellW, cy * cellH, cellW, cellH };
    SDL_RenderCopy(renderer, macroTex, &src, &drawLocation);
}

void drawDebris(SDL_Texture* rubble, int frame, const SDL_Rect& dest) {
    // Razor's wall sheet starts with the broken wall (metatile 33).
    if(frame == DestroyedStructure_Wall && GFXManager::usesMegaDriveSprites()
       && ModManager::instance().isRazorContentActive()) {
        auto* walls = pGFXManager->getZoomedObjPic(ObjPic_Wall, currentZoomlevel);
        const SDL_Rect src = calcSpriteSourceRect(walls, 0, 25, 0, 3);
        SDL_RenderCopy(renderer, walls, &src, &dest);
    } else {
        const SDL_Rect src = calcSpriteSourceRect(rubble, frame, 14);
        SDL_RenderCopy(renderer, rubble, &src, &dest);
    }
}

Uint32 trackVariantHash(int x, int y, int angle) noexcept {
    Uint32 h = static_cast<Uint32>(x) * 374761393u
             ^ static_cast<Uint32>(y) * 668265263u
             ^ static_cast<Uint32>(angle + 1) * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

void drawHighResTrackTile(SDL_Texture* pTracks, int trkCellW, int trkCellH, int numRows,
                          int tx, int ty, int angle, int tracktime, const SDL_Rect& drawLocation) {
    const Uint32 h = trackVariantHash(tx, ty, angle);
    const int row = (numRows > 1) ? static_cast<int>(h % static_cast<Uint32>(numRows)) : 0;
    const int col = (10 - angle) % 8;
    SDL_Rect trkSrc = { col * trkCellW, row * trkCellH, trkCellW, trkCellH };

    // Keep track heading continuous across tile borders while breaking up visual repetition.
    SDL_RendererFlip flip = SDL_FLIP_NONE;
    if((h & 4u) != 0u) {
        flip = static_cast<SDL_RendererFlip>(SDL_FLIP_HORIZONTAL | SDL_FLIP_VERTICAL);
    }
    if((col == 0 || col == 4) && ((h & 8u) != 0u)) {
        flip = static_cast<SDL_RendererFlip>(flip ^ SDL_FLIP_HORIZONTAL);
    } else if((col == 2 || col == 6) && ((h & 8u) != 0u)) {
        flip = static_cast<SDL_RendererFlip>(flip ^ SDL_FLIP_VERTICAL);
    }

    const float ageFade = static_cast<float>(TRACKSTIME - tracktime) / static_cast<float>(TRACKSTIME);
    // Subtler pressed-sand tracks with gentle per-tile wear variability (56%..82% strength).
    const float tileStrength = 0.56f + 0.26f * (static_cast<float>((h >> 8) & 0xFFu) / 255.0f);
    const Uint8 alpha = static_cast<Uint8>(std::clamp(ageFade * tileStrength * 255.0f, 0.0f, 255.0f));
    SDL_SetTextureAlphaMod(pTracks, alpha);
    SDL_RenderCopyEx(renderer, pTracks, &trkSrc, &drawLocation, 0.0, nullptr, flip);
}

void blitAlphaStripCell(SDL_Texture* stripTex, int cellIndex, int totalCells, const SDL_Rect& drawLocation) {
    int sw = 0, sh = 0;
    SDL_QueryTexture(stripTex, nullptr, nullptr, &sw, &sh);
    const int cellW = std::max(1, sw / totalCells);
    const int inset = (cellW >= 96) ? 1 : 0;
    SDL_Rect src = { cellIndex * cellW + inset, inset, cellW - 2 * inset, sh - 2 * inset };
    SDL_RenderCopy(renderer, stripTex, &src, &drawLocation);
}

bool blitHighResBaseTerrain(int displayTile, const Coord& location, const SDL_Rect& drawLocation) {
    if(!GFXManager::isHighResStyle() || !pGFXManager) {
        return false;
    }

    if(displayTile == Tile::TerrainTile_Sand) {
        SDL_Texture* sandMacro = pGFXManager->getHighResSandMacroTex();
        if(!sandMacro) return false;
        blitMacroCell(sandMacro, location, drawLocation);
        return true;
    }

    if(displayTile == Tile::TerrainTile_DunesFull) {
        SDL_Texture* dunesMacro = pGFXManager->getHighResDunesMacroTex();
        if(!dunesMacro) return false;
        blitMacroCell(dunesMacro, location, drawLocation);
        return true;
    }

    if(displayTile == Tile::TerrainTile_RockFull) {
        SDL_Texture* rockMacro = pGFXManager->getHighResRockMacroTex();
        if(!rockMacro) return false;
        blitMacroCell(rockMacro, location, drawLocation);
        return true;
    }

    if(displayTile >= Tile::TerrainTile_Rock && displayTile < Tile::TerrainTile_RockFull) {
        SDL_Texture* sandMacro = pGFXManager->getHighResSandMacroTex();
        SDL_Texture* rockAlpha = pGFXManager->getHighResRockAlphaTex();
        if(!sandMacro || !rockAlpha) return false;
        blitMacroCell(sandMacro, location, drawLocation);
        blitAlphaStripCell(rockAlpha, displayTile - Tile::TerrainTile_Rock, 20, drawLocation);
        return true;
    }

    if(displayTile == Tile::TerrainTile_MountainFull) {
        SDL_Texture* mtnMacro = pGFXManager->getHighResMountainMacroTex();
        if(!mtnMacro) return false;
        blitMacroCell(mtnMacro, location, drawLocation);
        return true;
    }

    if(displayTile == Tile::TerrainTile_SpiceFull) {
        SDL_Texture* spiceMacro = pGFXManager->getHighResSpiceMacroTex();
        if(!spiceMacro) return false;
        blitMacroCell(spiceMacro, location, drawLocation);
        return true;
    }

    if(displayTile == Tile::TerrainTile_ThickSpiceFull) {
        SDL_Texture* thickSpiceMacro = pGFXManager->getHighResThickSpiceMacroTex();
        if(!thickSpiceMacro) return false;
        blitMacroCell(thickSpiceMacro, location, drawLocation);
        return true;
    }

    if(displayTile >= Tile::TerrainTile_Mountain && displayTile < Tile::TerrainTile_MountainFull) {
        SDL_Texture* mtnAlpha = pGFXManager->getHighResMountainAlphaTex();
        SDL_Texture* sandMacro = pGFXManager->getHighResSandMacroTex();
        SDL_Texture* rockMacro = pGFXManager->getHighResRockMacroTex();
        SDL_Texture* rockAlpha = pGFXManager->getHighResRockAlphaTex();
        if(!mtnAlpha || !sandMacro || !rockMacro) return false;

        // Inspect cardinal neighbors so mountains bordering sand NEVER show jagged square rock corners!
        bool hasLowerRock = false;
        int anyRockMask = 0;
        if(currentGameMap) {
            auto checkNeighbor = [&](int nx, int ny, int bit) {
                if(!currentGameMap->tileExists(nx, ny)) {
                    anyRockMask |= bit;
                    return;
                }
                const Tile* nt = currentGameMap->getTile(nx, ny);
                const int nType = nt->getType();
                if(nType == Terrain_Rock || nType == Terrain_Slab) {
                    hasLowerRock = true;
                    anyRockMask |= bit;
                } else if(nType == Terrain_Mountain) {
                    anyRockMask |= bit;
                }
            };
            checkNeighbor(location.x,     location.y - 1, 1);
            checkNeighbor(location.x + 1, location.y,     2);
            checkNeighbor(location.x,     location.y + 1, 4);
            checkNeighbor(location.x - 1, location.y,     8);
        } else {
            anyRockMask = 15;
            hasLowerRock = true;
        }

        if(!hasLowerRock) {
            // Mountain sitting directly on sand: seamless 3x3 sand underneath!
            blitMacroCell(sandMacro, location, drawLocation);
        } else if(anyRockMask == 15) {
            // Mountain completely enclosed by rock/mountain plateau
            blitMacroCell(rockMacro, location, drawLocation);
        } else if(rockAlpha) {
            // Mountain right at a rock-to-sand coastline: seamless rock on rock sides, sand on sand sides!
            blitMacroCell(sandMacro, location, drawLocation);
            blitAlphaStripCell(rockAlpha, anyRockMask, 20, drawLocation);
        } else {
            blitMacroCell(rockMacro, location, drawLocation);
        }

        blitAlphaStripCell(mtnAlpha, displayTile - Tile::TerrainTile_Mountain, 16, drawLocation);
        return true;
    }

    return false;
}

} // namespace

void Tile::blitGround(int xPos, int yPos) {
    // Skip terrain rendering when a regular Dune building occupies this
    // tile (the building sprite is opaque and fully covers the tile —
    // drawing terrain underneath would just be wasted work). DuneCity
    // zone structures are an exception: their density=0 cells are
    // transparent so the player sees the Micropolis-style empty plot
    // (colored zone tint + dotted border) underneath. Without this
    // exception, fresh-zoned tiles render as solid black. Dune2R's transparent
    // sprites and crossfade also need the terrain beneath their footprints.
    // Standalone DuneCity civic skins need it even with that crossfade off:
    // their per-house graphics choice is independent of the Dune2R fade.
    if (hasANonInfantryGroundObject()) {
        const ObjectBase* groundObject = getNonInfantryGroundObject();
        if (groundObject != nullptr && groundObject->isAStructure()
            && !hasCityZone()
            && pGFXManager->getDune2RVisualBlend() == 0
            && !GFXManager::isHighResStyle()
            && !DuneCity::shouldDrawTerrainBelowStructure(groundObject->getItemID())) {
            return;
        }
    }

    const auto zoomed_tilesize = world2zoomedWorld(TILESIZE);
    const int drawnTilesize = dune2rWorldExtent(zoomed_tilesize);
    SDL_Rect drawLocation = { xPos, yPos, drawnTilesize, drawnTilesize };

    const int terrainTile = getTerrainTile();
    int displayTile = terrainTile;
    if(type == Terrain_Dunes && GFXManager::activeGraphicsStyle() == GRAPHICS_STYLE_MEGADRIVE && currentGameMap) {
        const auto isDune = [](int x, int y) {
            return !currentGameMap->tileExists(x, y) || currentGameMap->getTile(x, y)->getType() == Terrain_Dunes;
        };
        const bool n = isDune(location.x, location.y - 1);
        const bool e = isDune(location.x + 1, location.y);
        const bool s = isDune(location.x, location.y + 1);
        const bool w = isDune(location.x - 1, location.y);
        const int cm = ((n && w && isDune(location.x - 1, location.y - 1)) ? 1 : 0)
                     | ((n && e && isDune(location.x + 1, location.y - 1)) ? 2 : 0)
                     | ((s && e && isDune(location.x + 1, location.y + 1)) ? 4 : 0)
                     | ((s && w && isDune(location.x - 1, location.y + 1)) ? 8 : 0);
        displayTile = TerrainTile_Dunes + cm;
    }
    SDL_Rect source;
    {
        const auto indexX = displayTile % NUM_TERRAIN_TILES_X;
        const auto indexY = displayTile / NUM_TERRAIN_TILES_X;
        source = { indexX*zoomed_tilesize, indexY*zoomed_tilesize, zoomed_tilesize, zoomed_tilesize };
    }

    // Draw terrain under destroyed-structure overlays as well. Some custom
    // rubble/prebuild tiles intentionally use transparency around debris; if
    // the terrain is skipped those transparent pixels reveal the renderer's
    // black clear color as solid rectangles.
    {
        SDL_Texture* terrainSprite = sprite[currentZoomlevel];
        const unsigned int terrainObjPic = getTerrainObjPic(type);
        if(terrainObjPic != ObjPic_Terrain) {
            terrainSprite = pGFXManager->getZoomedObjPic(terrainObjPic, currentZoomlevel);
        }
        const int srcTileW = std::max(1, getWidth(terrainSprite) / NUM_TERRAIN_TILES_X);
        const int srcTileH = std::max(1, getHeight(terrainSprite) / NUM_TERRAIN_TILES_Y);
        const int inset = (srcTileW >= 96) ? 1 : 0;
        source = {
            (displayTile % NUM_TERRAIN_TILES_X) * srcTileW + inset,
            (displayTile / NUM_TERRAIN_TILES_X) * srcTileH + inset,
            srcTileW - 2 * inset,
            srcTileH - 2 * inset
        };
        bool drewRawMegaDrive = false;
        if(terrainObjPic == ObjPic_Terrain && currentGameMap) {
            const int rawMeta = getDrawnMegaDriveMetatile();
            if(rawMeta >= 0) {
                if(SDL_Texture* mdMetaTex = pGFXManager->getMegaDriveMetatilesTex(currentZoomlevel, currentGameMap->getMegaDriveMetatileSheet())) {
                    SDL_Rect mdSrc = { (rawMeta % 16) * zoomed_tilesize, (rawMeta / 16) * zoomed_tilesize,
                                       zoomed_tilesize, zoomed_tilesize };
                    SDL_RenderCopy(renderer, mdMetaTex, &mdSrc, &drawLocation);
                    drewRawMegaDrive = true;
                }
            }
        }
        if(!drewRawMegaDrive) {
            if(!(terrainObjPic == ObjPic_Terrain && blitHighResBaseTerrain(displayTile, location, drawLocation))) {
                SDL_RenderCopy(renderer, terrainSprite, &source, &drawLocation);
            }
        }

        if(pGFXManager->isDune2RGraphicsActive() && pGFXManager->getDune2RVisualBlend() > 0) {
            drawEnhancedGround(terrainTile, currentGame->isObserving(),
                               pLocalHouse ? pLocalHouse->getTeamID() : -1, drawLocation);
        }
    }

    // DuneCity: overlay an auto-tiled road sprite when the tile carries a
    // player-placed Road structure. Roads sit on rock terrain (placement
    // rule), and connect visually only to neighboring roads — concrete
    // slabs render as plain concrete and do *not* trigger road auto-tiling.
    if (isRoad_ && currentGame && currentGame->isCitySimEnabled()) {
        SDL_Texture* cityRoadTex = pGFXManager->getZoomedObjPic(ObjPic_CityRoad, currentZoomlevel);
        if (cityRoadTex) {
            const bool up    = !currentGameMap->tileExists(location.x, location.y - 1)
                               || currentGameMap->getTile(location.x, location.y - 1)->isRoadConnection();
            const bool right = !currentGameMap->tileExists(location.x + 1, location.y)
                               || currentGameMap->getTile(location.x + 1, location.y)->isRoadConnection();
            const bool down  = !currentGameMap->tileExists(location.x, location.y + 1)
                               || currentGameMap->getTile(location.x, location.y + 1)->isRoadConnection();
            const bool left  = !currentGameMap->tileExists(location.x - 1, location.y)
                               || currentGameMap->getTile(location.x - 1, location.y)->isRoadConnection();
            const int mask = ((int)up) | ((int)right << 1) | ((int)down << 2) | ((int)left << 3);
            const int roadCellW = std::max(1, getWidth(cityRoadTex) / 16);
            const int roadCellH = std::max(1, getHeight(cityRoadTex));
            SDL_Rect roadSrc = { mask * roadCellW, 0, roadCellW, roadCellH };
            SDL_RenderCopy(renderer, cityRoadTex, &roadSrc, &drawLocation);
        }
    }

    if (destroyedStructureTile != DestroyedStructure_None) {
        SDL_Texture* pDestroyedStructureTex = pGFXManager->getZoomedObjPic(ObjPic_DestroyedStructure, currentZoomlevel);
        drawDebris(pDestroyedStructureTex, destroyedStructureTile, drawLocation);
    }

    if ((!currentGame->isObserving() && isFoggedByTeam(pLocalHouse->getTeamID())))
        return;

    // tracks
    const bool highResTracks = GFXManager::isHighResStyle();
    SDL_Texture* pTracks = highResTracks ? pGFXManager->getHighResTracksTex() : nullptr;
    if(pTracks == nullptr) {
        pTracks = pGFXManager->getZoomedObjPic(ObjPic_Terrain_Tracks, currentZoomlevel);
    }
    const int trkCellW = std::max(1, getWidth(pTracks) / 8);
    const int trkTexH = getHeight(pTracks);
    const int trkNumRows = (highResTracks && trkCellW > 0 && trkTexH >= trkCellW * 2)
        ? std::max(1, trkTexH / trkCellW) : 1;
    const int trkCellH = std::max(1, trkTexH / trkNumRows);
    for (auto i = 0; i < NUM_ANGLES; i++) {
        const auto tracktime = static_cast<int>(currentGame->getGameCycleCount() - tracksCreationTime[i]);
        if ((tracksCreationTime[i] != 0) && (tracktime < TRACKSTIME)) {
            if(highResTracks) {
                drawHighResTrackTile(pTracks, trkCellW, trkCellH, trkNumRows,
                                     location.x, location.y, i, tracktime, drawLocation);
            } else {
                SDL_Rect trkSrc = { ((10 - i) % 8) * trkCellW, 0, trkCellW, trkCellH };
                SDL_SetTextureAlphaMod(pTracks, std::min(255, 256 * (TRACKSTIME - tracktime) / TRACKSTIME));
                SDL_RenderCopy(renderer, pTracks, &trkSrc, &drawLocation);
            }
        }
    }
    SDL_SetTextureAlphaMod(pTracks, 255);

    // damage
    for (const auto& damageItem : damage) {
        SDL_Rect dest = { screenborder->world2screenX(damageItem.realPos.x) - drawnTilesize / 2,
            screenborder->world2screenY(damageItem.realPos.y) - drawnTilesize / 2,
            drawnTilesize,
            drawnTilesize };

        if (damageItem.damageType == Terrain_RockDamage) {
            SDL_Texture* pRockDmg = pGFXManager->getZoomedObjPic(ObjPic_RockDamage, currentZoomlevel);
            const int cellW = std::max(1, getWidth(pRockDmg) / 6);
            SDL_Rect dmgSrc = { damageItem.tile * cellW, 0, cellW, getHeight(pRockDmg) };
            SDL_RenderCopy(renderer, pRockDmg, &dmgSrc, &dest);
        }
        else {
            SDL_Texture* pSandDmg = pGFXManager->getZoomedObjPic(ObjPic_SandDamage, currentZoomlevel);
            const int cellW = std::max(1, getWidth(pSandDmg) / 3);
            SDL_Rect dmgSrc = { damageItem.tile * cellW, 0, cellW, getHeight(pSandDmg) };
            SDL_RenderCopy(renderer, pSandDmg, &dmgSrc, &drawLocation);
        }
    }

    // Stefan's native SimCity skin uses coloured R/C/I tile fills and borders
    // as part of its zoning presentation. They are drawn independently of the
    // building atlas, so allowing them beneath a transparent Dune2 Compact
    // produces bright green/blue/yellow rectangles around the replacement.
    // Keep the markers for SimCity, but suppress them for the owning house's
    // Dune2 skin.
    bool drawCityZoneOverlay = hasCityZone();
    if (drawCityZoneOverlay) {
        const ObjectBase* zoneObject = getNonInfantryGroundObject();
        const House* zoneOwner = zoneObject ? zoneObject->getOwner() : nullptr;
        if (zoneOwner && pGFXManager->isDuneCityHouseUsingDune2(zoneOwner->getHouseID())) {
            drawCityZoneOverlay = false;
        }
    }
    if (drawCityZoneOverlay) {
        Uint8 baseR = 0, baseG = 0, baseB = 0;
        Uint8 borderR = 0, borderG = 0, borderB = 0;
        
        switch (cityZoneType_) {
            case DuneCity::ZoneType::Residential:
                baseR = 0; baseG = 200; baseB = 0;
                borderR = 0; borderG = 255; borderB = 0;
                break;
            case DuneCity::ZoneType::Commercial:
                baseR = 0; baseG = 0; baseB = 200;
                borderR = 0; borderG = 100; borderB = 255;
                break;
            case DuneCity::ZoneType::Industrial:
                baseR = 200; baseG = 200; baseB = 0;
                borderR = 255; borderG = 255; borderB = 0;
                break;
            default:
                break;
        }
        
        Uint8 alpha = 80 + cityZoneDensity_ * 10;
        
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(renderer, baseR, baseG, baseB, alpha);
        SDL_RenderFillRect(renderer, &drawLocation);
        
        SDL_SetRenderDrawColor(renderer, borderR, borderG, borderB, 255);
        for (int i = 0; i < 2; i++) {
            SDL_Rect borderRect = { drawLocation.x + i, drawLocation.y + i, 
                                     drawLocation.w - 2*i, drawLocation.h - 2*i };
            SDL_RenderDrawRect(renderer, &borderRect);
        }
        
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    }
}

void Tile::collectAndBlitBaseGround(int xPos, int yPos, Uint8 dune2rBlend, bool observing,
                                    int localTeam, bool citySimEnabled, Uint32 gameCycle,
                                    int zoomedTileSize, int drawnTileSize, GroundRenderLists& lists) {
    bool hasAnyObject = false;
    if(hasANonInfantryGroundObject()) {
        lists.nonInfantryTiles.push_back(this);
        hasAnyObject = true;
    }
    if(hasAnUndergroundUnit()) {
        lists.undergroundTiles.push_back(this);
        hasAnyObject = true;
    }
    if(!deadUnits.empty()) {
        lists.deadUnitTiles.push_back(this);
    }
    if(hasInfantry()) {
        lists.infantryTiles.push_back(this);
        hasAnyObject = true;
    }
    if(hasAnAirUnit()) {
        lists.airUnitTiles.push_back(this);
        hasAnyObject = true;
    }
    if(hasAnyObject) {
        lists.occupiedTiles.push_back(this);
    }

    if(hasANonInfantryGroundObject()) {
        const ObjectBase* groundObject = getNonInfantryGroundObject();
        if(groundObject != nullptr && groundObject->isAStructure()
           && !hasCityZone()
           && dune2rBlend == 0
           && !GFXManager::isHighResStyle()
           && !DuneCity::shouldDrawTerrainBelowStructure(groundObject->getItemID())) {
            return;
        }
    }

    const int tileIndex = getTerrainTile();
    const unsigned int terrainObjPic = getTerrainObjPic(type);
    if(terrainObjPic == ObjPic_Terrain) {
        SDL_Rect drawLocation = { xPos, yPos, drawnTileSize, drawnTileSize };
        bool drewRawMegaDrive = false;
        if(currentGameMap) {
            const int rawMeta = getDrawnMegaDriveMetatile();
            if(rawMeta >= 0) {
                if(SDL_Texture* mdMetaTex = pGFXManager->getMegaDriveMetatilesTex(currentZoomlevel, currentGameMap->getMegaDriveMetatileSheet())) {
                    SDL_Rect mdSrc = {
                        (rawMeta % 16) * zoomedTileSize,
                        (rawMeta / 16) * zoomedTileSize,
                        zoomedTileSize, zoomedTileSize
                    };
                    SDL_RenderCopy(renderer, mdMetaTex, &mdSrc, &drawLocation);
                    drewRawMegaDrive = true;
                }
            }
        }
        if(!drewRawMegaDrive) {
            int displayTile = tileIndex;
            if(type == Terrain_Dunes && GFXManager::activeGraphicsStyle() == GRAPHICS_STYLE_MEGADRIVE && currentGameMap) {
                const auto isDune = [](int x, int y) {
                    return !currentGameMap->tileExists(x, y) || currentGameMap->getTile(x, y)->getType() == Terrain_Dunes;
                };
                const bool n = isDune(location.x, location.y - 1);
                const bool e = isDune(location.x + 1, location.y);
                const bool s = isDune(location.x, location.y + 1);
                const bool w = isDune(location.x - 1, location.y);
                const int cm = ((n && w && isDune(location.x - 1, location.y - 1)) ? 1 : 0)
                             | ((n && e && isDune(location.x + 1, location.y - 1)) ? 2 : 0)
                             | ((s && e && isDune(location.x + 1, location.y + 1)) ? 4 : 0)
                             | ((s && w && isDune(location.x - 1, location.y + 1)) ? 8 : 0);
                displayTile = TerrainTile_Dunes + cm;
            }
            if(!blitHighResBaseTerrain(displayTile, location, drawLocation)) {
                SDL_Texture* baseTerrainTex = sprite[currentZoomlevel];
                static SDL_Texture* cachedBaseTex = nullptr;
                static int cachedBaseTileW = 16;
                static int cachedBaseTileH = 16;
                static int cachedBaseInset = 0;
                if(baseTerrainTex != cachedBaseTex) {
                    int texW = 0, texH = 0;
                    SDL_QueryTexture(baseTerrainTex, nullptr, nullptr, &texW, &texH);
                    cachedBaseTex = baseTerrainTex;
                    cachedBaseTileW = std::max(1, texW / NUM_TERRAIN_TILES_X);
                    cachedBaseTileH = std::max(1, texH / NUM_TERRAIN_TILES_Y);
                    cachedBaseInset = (cachedBaseTileW >= 96) ? 1 : 0;
                }
                const int srcTileW = cachedBaseTileW;
                const int srcTileH = cachedBaseTileH;
                const int inset = cachedBaseInset;
                SDL_Rect source = {
                    (displayTile % NUM_TERRAIN_TILES_X) * srcTileW + inset,
                    (displayTile / NUM_TERRAIN_TILES_X) * srcTileH + inset,
                    srcTileW - 2 * inset, srcTileH - 2 * inset
                };
                SDL_RenderCopy(renderer, baseTerrainTex, &source, &drawLocation);
            }
        }
    } else {
        lists.specialTerrain.push_back({this, xPos, yPos, tileIndex});
    }

    if(dune2rBlend != 0) {
        lists.enhancedTerrain.push_back({this, xPos, yPos, tileIndex});
    }

    if(isRoad_ && citySimEnabled) {
        lists.roads.push_back({this, xPos, yPos, 0});
    }

    if(destroyedStructureTile != DestroyedStructure_None) {
        lists.destroyedStructures.push_back({this, xPos, yPos, destroyedStructureTile});
    }

    if(!observing && isFoggedByTeam(localTeam)) {
        return;
    }

    for(int i = 0; i < NUM_ANGLES; ++i) {
        if(tracksCreationTime[i] != 0 && static_cast<int>(gameCycle - tracksCreationTime[i]) < TRACKSTIME) {
            lists.tracks.push_back({this, xPos, yPos, 0});
            break;
        }
    }

    if(!damage.empty()) {
        bool hasRock = false;
        bool hasSand = false;
        for(const auto& item : damage) {
            if(item.damageType == Terrain_RockDamage) hasRock = true;
            else hasSand = true;
        }
        if(hasRock) lists.rockDamage.push_back({this, xPos, yPos, 0});
        if(hasSand) lists.sandDamage.push_back({this, xPos, yPos, 0});
    }

    if(hasCityZone()) {
        lists.cityZones.push_back({this, xPos, yPos, 0});
    }
}

namespace {

/// The cars on the roads in view. Roads under the fog of war show no live traffic.
void drawCityCars(const std::vector<GroundTileDraw>& roads, bool observing, int localTeam, Uint32 gameCycle,
                  int zoomedTileSize, int drawnTileSize) {
    static DuneCity::CityTrafficView trafficView;       // only a picture, see CityTrafficView.h
    const auto* city = currentGame->getCitySimulation();
    SDL_Texture* cars = pGFXManager->getZoomedObjPic(ObjPic_CityCar, currentZoomlevel);
    if(city == nullptr || !city->isInitialized() || cars == nullptr) return;

    trafficView.update(*currentGameMap, *city, gameCycle);
    const int cell = std::max(1, getWidth(cars) / DuneCity::CityTrafficView::headings);
    const int drawnCell = drawnTileSize * 3 / 8;
    float scaleX = 1, scaleY = 1;
    SDL_RenderGetScale(renderer, &scaleX, &scaleY);
    for(const auto& entry : roads) {
        const Tile* tile = entry.tile;
        if(!observing && tile->isFoggedByTeam(localTeam)) continue;
        trafficView.forCarsOn(tile->getLocation().x, tile->getLocation().y, [&](const auto& car, const auto& pose) {
            const SDL_Rect source = { pose.heading * cell, car.colour * cell, cell, cell };
            // On whole pixels of the board, which has more of them than map units on a high-density screen.
            const SDL_FRect dest = { entry.xPos + std::round((pose.x * drawnTileSize - drawnCell / 2.f) * scaleX) / scaleX,
                                     entry.yPos + std::round((pose.y * drawnTileSize - drawnCell / 2.f) * scaleY) / scaleY,
                                     static_cast<float>(drawnCell), static_cast<float>(drawnCell) };
            SDL_SetTextureAlphaMod(cars, static_cast<Uint8>(car.opacity * 255));
            SDL_RenderCopyF(renderer, cars, &source, &dest);
        });
    }
    SDL_SetTextureAlphaMod(cars, 255);
}

} // namespace

void Tile::flushGroundRenderLists(const GroundRenderLists& lists, bool observing,
                                  int localTeam, Uint32 gameCycle,
                                  int zoomedTileSize, int drawnTileSize) {
    if(!lists.specialTerrain.empty()) {
        SDL_Texture* lastSpecTex = nullptr;
        int srcTileW = 16, srcTileH = 16, inset = 0;
        for(const auto& entry : lists.specialTerrain) {
            SDL_Texture* terrainSprite = pGFXManager->getZoomedObjPic(
                getTerrainObjPic(entry.tile->type), currentZoomlevel);
            if(terrainSprite != lastSpecTex) {
                int texW = 0, texH = 0;
                SDL_QueryTexture(terrainSprite, nullptr, nullptr, &texW, &texH);
                lastSpecTex = terrainSprite;
                srcTileW = std::max(1, texW / NUM_TERRAIN_TILES_X);
                srcTileH = std::max(1, texH / NUM_TERRAIN_TILES_Y);
                inset = (srcTileW >= 96) ? 1 : 0;
            }
            SDL_Rect source = {
                (entry.tileIndex % NUM_TERRAIN_TILES_X) * srcTileW + inset,
                (entry.tileIndex / NUM_TERRAIN_TILES_X) * srcTileH + inset,
                srcTileW - 2 * inset, srcTileH - 2 * inset
            };
            SDL_Rect drawLocation = { entry.xPos, entry.yPos, drawnTileSize, drawnTileSize };
            SDL_RenderCopy(renderer, terrainSprite, &source, &drawLocation);
        }
    }

    if(!lists.enhancedTerrain.empty()) {
        for(const auto& entry : lists.enhancedTerrain) {
            SDL_Rect drawLocation = { entry.xPos, entry.yPos, drawnTileSize, drawnTileSize };
            entry.tile->drawEnhancedGround(entry.tileIndex, observing, localTeam, drawLocation);
        }
    }

    if(!lists.roads.empty()) {
        if(SDL_Texture* cityRoadTex = pGFXManager->getZoomedObjPic(ObjPic_CityRoad, currentZoomlevel)) {
            const int roadCellW = std::max(1, getWidth(cityRoadTex) / 16);
            const int roadCellH = std::max(1, getHeight(cityRoadTex));
            for(const auto& entry : lists.roads) {
                const Tile* t = entry.tile;
                const int lx = t->location.x;
                const int ly = t->location.y;
                const bool up    = !currentGameMap->tileExists(lx, ly - 1) || currentGameMap->getTile(lx, ly - 1)->isRoadConnection();
                const bool right = !currentGameMap->tileExists(lx + 1, ly) || currentGameMap->getTile(lx + 1, ly)->isRoadConnection();
                const bool down  = !currentGameMap->tileExists(lx, ly + 1) || currentGameMap->getTile(lx, ly + 1)->isRoadConnection();
                const bool left  = !currentGameMap->tileExists(lx - 1, ly) || currentGameMap->getTile(lx - 1, ly)->isRoadConnection();
                const int mask = ((int)up) | ((int)right << 1) | ((int)down << 2) | ((int)left << 3);
                SDL_Rect roadSrc = { mask * roadCellW, 0, roadCellW, roadCellH };
                SDL_Rect drawLocation = { entry.xPos, entry.yPos, drawnTileSize, drawnTileSize };
                SDL_RenderCopy(renderer, cityRoadTex, &roadSrc, &drawLocation);
            }
        }
        drawCityCars(lists.roads, observing, localTeam, gameCycle, zoomedTileSize, drawnTileSize);
    }

    if(!lists.destroyedStructures.empty()) {
        SDL_Texture* pDestroyedStructureTex = pGFXManager->getZoomedObjPic(ObjPic_DestroyedStructure, currentZoomlevel);
        for(const auto& entry : lists.destroyedStructures) {
            SDL_Rect drawLocation = { entry.xPos, entry.yPos, drawnTileSize, drawnTileSize };
            drawDebris(pDestroyedStructureTex, entry.tileIndex, drawLocation);
        }
    }

    if(!lists.tracks.empty()) {
        const bool highResTracks = GFXManager::isHighResStyle();
        SDL_Texture* pTracks = highResTracks ? pGFXManager->getHighResTracksTex() : nullptr;
        if(pTracks == nullptr) {
            pTracks = pGFXManager->getZoomedObjPic(ObjPic_Terrain_Tracks, currentZoomlevel);
        }
        const int trkCellW = std::max(1, getWidth(pTracks) / 8);
        const int trkTexH = getHeight(pTracks);
        const int trkNumRows = (highResTracks && trkCellW > 0 && trkTexH >= trkCellW * 2)
            ? std::max(1, trkTexH / trkCellW) : 1;
        const int trkCellH = std::max(1, trkTexH / trkNumRows);
        for(const auto& entry : lists.tracks) {
            const Tile* t = entry.tile;
            SDL_Rect drawLocation = { entry.xPos, entry.yPos, drawnTileSize, drawnTileSize };
            for(int i = 0; i < NUM_ANGLES; ++i) {
                const auto tracktime = static_cast<int>(gameCycle - t->tracksCreationTime[i]);
                if(t->tracksCreationTime[i] != 0 && tracktime < TRACKSTIME) {
                    if(highResTracks) {
                        drawHighResTrackTile(pTracks, trkCellW, trkCellH, trkNumRows,
                                             t->location.x, t->location.y, i, tracktime, drawLocation);
                    } else {
                        SDL_Rect source = { ((10 - i) % 8) * trkCellW, 0, trkCellW, trkCellH };
                        SDL_SetTextureAlphaMod(pTracks, std::min(255, 256 * (TRACKSTIME - tracktime) / TRACKSTIME));
                        SDL_RenderCopy(renderer, pTracks, &source, &drawLocation);
                    }
                }
            }
        }
        SDL_SetTextureAlphaMod(pTracks, 255);
    }

    if(!lists.rockDamage.empty()) {
        SDL_Texture* pRockDamage = pGFXManager->getZoomedObjPic(ObjPic_RockDamage, currentZoomlevel);
        const int rdCellW = std::max(1, getWidth(pRockDamage) / 6);
        const int rdCellH = std::max(1, getHeight(pRockDamage));
        for(const auto& entry : lists.rockDamage) {
            for(const auto& damageItem : entry.tile->damage) {
                if(damageItem.damageType != Terrain_RockDamage) continue;
                SDL_Rect source = { damageItem.tile * rdCellW, 0, rdCellW, rdCellH };
                SDL_Rect dest = {
                    screenborder->world2screenX(damageItem.realPos.x) - drawnTileSize / 2,
                    screenborder->world2screenY(damageItem.realPos.y) - drawnTileSize / 2,
                    drawnTileSize, drawnTileSize
                };
                SDL_RenderCopy(renderer, pRockDamage, &source, &dest);
            }
        }
    }

    if(!lists.sandDamage.empty()) {
        SDL_Texture* pSandDamage = pGFXManager->getZoomedObjPic(ObjPic_SandDamage, currentZoomlevel);
        const int sdCellW = std::max(1, getWidth(pSandDamage) / 3);
        const int sdCellH = std::max(1, getHeight(pSandDamage));
        for(const auto& entry : lists.sandDamage) {
            SDL_Rect drawLocation = { entry.xPos, entry.yPos, drawnTileSize, drawnTileSize };
            for(const auto& damageItem : entry.tile->damage) {
                if(damageItem.damageType == Terrain_RockDamage) continue;
                SDL_Rect source = { damageItem.tile * sdCellW, 0, sdCellW, sdCellH };
                SDL_RenderCopy(renderer, pSandDamage, &source, &drawLocation);
            }
        }
    }

    if(!lists.cityZones.empty()) {
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        for(const auto& entry : lists.cityZones) {
            const Tile* t = entry.tile;
            const ObjectBase* zoneObject = t->getNonInfantryGroundObject();
            const House* zoneOwner = zoneObject ? zoneObject->getOwner() : nullptr;
            if(zoneOwner && pGFXManager->isDuneCityHouseUsingDune2(zoneOwner->getHouseID())) {
                continue;
            }
            Uint8 baseR = 0, baseG = 0, baseB = 0;
            Uint8 borderR = 0, borderG = 0, borderB = 0;
            switch(t->cityZoneType_) {
                case DuneCity::ZoneType::Residential:
                    baseR = 0; baseG = 200; baseB = 0;
                    borderR = 0; borderG = 255; borderB = 0;
                    break;
                case DuneCity::ZoneType::Commercial:
                    baseR = 0; baseG = 0; baseB = 200;
                    borderR = 0; borderG = 100; borderB = 255;
                    break;
                case DuneCity::ZoneType::Industrial:
                    baseR = 200; baseG = 200; baseB = 0;
                    borderR = 255; borderG = 255; borderB = 0;
                    break;
                default:
                    break;
            }
            const Uint8 alpha = 80 + t->cityZoneDensity_ * 10;
            SDL_Rect drawLocation = { entry.xPos, entry.yPos, drawnTileSize, drawnTileSize };
            SDL_SetRenderDrawColor(renderer, baseR, baseG, baseB, alpha);
            SDL_RenderFillRect(renderer, &drawLocation);
            SDL_SetRenderDrawColor(renderer, borderR, borderG, borderB, 255);
            for(int i = 0; i < 2; ++i) {
                SDL_Rect borderRect = { drawLocation.x + i, drawLocation.y + i,
                                        drawLocation.w - 2 * i, drawLocation.h - 2 * i };
                SDL_RenderDrawRect(renderer, &borderRect);
            }
        }
        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    }
}

void Tile::blitStructures(int xPos, int yPos) const {
    if (!hasANonInfantryGroundObject())
        return;

    ObjectBase* pObject = getNonInfantryGroundObject();
    if (!pObject->isAStructure())
        return;

    //if got a structure, draw the structure, and dont draw any terrain because wont be seen
    StructureBase* pStructure = static_cast<StructureBase*>(pObject);

    for (auto i = pStructure->getX(); i < pStructure->getX() + pStructure->getStructureSizeX(); i++) {
        for (auto j = pStructure->getY(); j < pStructure->getY() + pStructure->getStructureSizeY(); j++) {
            if (screenborder->isTileInsideScreen(Coord(i, j))
                && currentGameMap->tileExists(i, j) && ((currentGame->isObserving() || currentGameMap->getTile(i, j)->isExploredByTeam(pLocalHouse->getTeamID())) || debug))
            {
                pStructure->setFogged((!currentGame->isObserving() && isFoggedByTeam(pLocalHouse->getTeamID())));

                if ((i == location.x) && (j == location.y)) {
                    //only this tile will draw it, so will be drawn only once
                    pStructure->blitToScreen();
                }

                return;
            }
        }
    }
}

void Tile::blitUndergroundUnits(int xPos, int yPos) const {
    if (!hasAnUndergroundUnit() || (!currentGame->isObserving() && isFoggedByTeam(pLocalHouse->getTeamID())))
        return;

    auto current = getUndergroundUnit();

    if ((currentGame->isObserving() || current->isVisible(pLocalHouse->getTeamID()))) {
        if (location == current->getLocation()) {
            current->blitToScreen();
        }
    }
}

void Tile::blitDeadUnits(int xPos, int yPos) {
    if ((!currentGame->isObserving() && isFoggedByTeam(pLocalHouse->getTeamID())))
        return;

    const auto zoomed_tile = world2zoomedWorld(TILESIZE);
    const int drawnTile = dune2rWorldExtent(zoomed_tile);

    for (const auto& deadUnit : deadUnits) {
        if(deadUnit.type == DeadUnit_Infantry && deadUnit.dune2rVisualToken != 0
           && pGFXManager->drawEnhancedInfantryFall(
               deadUnit.dune2rVisualToken, deadUnit.house, currentGame->getGameTime(),
               screenborder->world2screenX(deadUnit.realPos.x),
               screenborder->world2screenY(deadUnit.realPos.y))) {
            continue;
        }
        int frameIdx = 0;
        SDL_Texture* pTexture = nullptr;
        switch (deadUnit.type) {
            case DeadUnit_Infantry: {
                pTexture = pGFXManager->getZoomedObjPic(ObjPic_DeadInfantry, deadUnit.house, currentZoomlevel);
                frameIdx = (deadUnit.timer < 1000 && deadUnit.onSand) ? 1 : 0;
            } break;

            case DeadUnit_Infantry_Squashed1: {
                pTexture = pGFXManager->getZoomedObjPic(ObjPic_DeadInfantry, deadUnit.house, currentZoomlevel);
                frameIdx = 4;
            } break;

            case DeadUnit_Infantry_Squashed2: {
                pTexture = pGFXManager->getZoomedObjPic(ObjPic_DeadInfantry, deadUnit.house, currentZoomlevel);
                frameIdx = 5;
            } break;

            case DeadUnit_Carrall: {
                pTexture = pGFXManager->getZoomedObjPic(ObjPic_DeadAirUnit, deadUnit.house, currentZoomlevel);
                if (deadUnit.onSand) {
                    frameIdx = (deadUnit.timer < 1000) ? 5 : 4;
                }
                else {
                    frameIdx = 3;
                }
            } break;

            case DeadUnit_Ornithopter: {
                pTexture = pGFXManager->getZoomedObjPic(ObjPic_DeadAirUnit, deadUnit.house, currentZoomlevel);
                if (deadUnit.onSand) {
                    frameIdx = (deadUnit.timer < 1000) ? 2 : 1;
                }
                else {
                    frameIdx = 0;
                }
            } break;

            case DeadUnit_EliteOrnithopter: {
                pTexture = pGFXManager->getZoomedObjPic(ObjPic_DeadEliteAirUnit, deadUnit.house, currentZoomlevel);
                if (deadUnit.onSand) {
                    frameIdx = (deadUnit.timer < 1000) ? 2 : 1;
                }
                else {
                    frameIdx = 0;
                }
            } break;

            default:
                break;
        }

        if (pTexture != nullptr) {
            const int cellW = std::max(1, getWidth(pTexture) / 6);
            const int cellH = std::max(1, getHeight(pTexture));
            SDL_Rect source = { frameIdx * cellW, 0, cellW, cellH };
            SDL_Rect dest = { screenborder->world2screenX(deadUnit.realPos.x) - drawnTile / 2,
                screenborder->world2screenY(deadUnit.realPos.y) - drawnTile / 2,
                drawnTile,
                drawnTile };
            SDL_RenderCopy(renderer, pTexture, &source, &dest);
        }
    }
}

void Tile::blitInfantry(int xPos, int yPos) {
    if ((!currentGame->isObserving() && isFoggedByTeam(pLocalHouse->getTeamID())))
        return;

    for (auto objectID : assignedInfantryList) {
        auto pInfantry = static_cast<InfantryBase*>(currentGame->getObjectManager().getObject(objectID));
        if (pInfantry == nullptr) {
            continue;
        }

        if ((currentGame->isObserving() || pInfantry->isVisible(pLocalHouse->getTeamID()))) {
            if (location == pInfantry->getLocation()) {
                pInfantry->blitToScreen();
            }
        }
    }
}

void Tile::blitNonInfantryGroundUnits(int xPos, int yPos) {
    if ((!currentGame->isObserving() && isFoggedByTeam(pLocalHouse->getTeamID())))
        return;

    for (auto objectID : assignedNonInfantryGroundObjectList) {
        auto pObject = currentGame->getObjectManager().getObject(objectID);

        if (pObject->isAUnit() && (currentGame->isObserving() || pObject->isVisible(pLocalHouse->getTeamID()))) {
            if (location == pObject->getLocation()) {
                pObject->blitToScreen();
            }
        }
    }
}


void Tile::blitAirUnits(int xPos, int yPos) {
    for (auto objectID : assignedAirUnitList) {
        auto pAirUnit = static_cast<AirUnit*>(currentGame->getObjectManager().getObject(objectID));
        if (pAirUnit == nullptr) {
            continue;
        }

        if (!(!currentGame->isObserving() && isFoggedByTeam(pLocalHouse->getTeamID())) || (pAirUnit->getOwner() == pLocalHouse)) {
            if ((currentGame->isObserving() || pAirUnit->isVisible(pLocalHouse->getTeamID()))) {
                if (location == pAirUnit->getLocation()) {
                    pAirUnit->blitToScreen();
                }
            }
        }
    }
}

void Tile::blitSelectionRects(int xPos, int yPos) const {
    if ((!currentGame->isObserving() && isFoggedByTeam(pLocalHouse->getTeamID())))
        return;

    const auto blitObjectSelectionRect =
        [&](Uint32 objectID) {
        auto pObject = currentGame->getObjectManager().getObject(objectID);
        if (pObject == nullptr) {
            return;
        }

        // possibly draw selection rectangle multiple times, e.g. for structures
        if ((currentGame->isObserving() || pObject->isVisible(pLocalHouse->getTeamID()))) {
            if (pObject->isSelected()) {
                pObject->drawSelectionBox();
            }

            if (pObject->isSelectedByOtherPlayer()) {
                pObject->drawOtherPlayerSelectionBox();
            }
        }
    };

    // draw underground selection rectangles

    std::for_each(  assignedUndergroundUnitList.begin(),
                    assignedUndergroundUnitList.end(),
                    blitObjectSelectionRect);

    std::for_each(  assignedInfantryList.begin(),
                    assignedInfantryList.end(),
                    blitObjectSelectionRect);

    std::for_each(  assignedNonInfantryGroundObjectList.begin(),
                    assignedNonInfantryGroundObjectList.end(),
                    blitObjectSelectionRect);

    std::for_each(  assignedAirUnitList.begin(),
                    assignedAirUnitList.end(),
                    blitObjectSelectionRect);
}

void Tile::assignDeadUnit(Uint8 type, Uint8 house, const Coord& position,
                          Uint32 dune2rVisualToken)
{
    DEADUNITTYPE newDeadUnit;
    newDeadUnit.type = type;
    newDeadUnit.house = house;
    newDeadUnit.onSand = isSand() || isDunes();
    newDeadUnit.realPos = position;
    newDeadUnit.timer = 2000;
    newDeadUnit.dune2rVisualToken = dune2rVisualToken;

    deadUnits.push_back(newDeadUnit);

    // Tests build tiles without a map; the registry is rebuilt on load anyway.
    if(!deadUnitRegistered && currentGameMap != nullptr) {
        currentGameMap->registerDeadUnitTile(*this);
    }
}

void Tile::update_impl()
{
    deadUnits.erase(
        std::remove_if(std::begin(deadUnits), std::end(deadUnits),
            [](DEADUNITTYPE& dut)
            {
                if (0 == dut.timer)
                    return true;
                --dut.timer;
                return false;
            }),
        std::end(deadUnits));
}


bool Tile::isRoadConnection() const {
    if (isRoad_) return true;
    const auto* object = hasANonInfantryGroundObject() ? getNonInfantryGroundObject() : nullptr;
    return DuneCity::isTrafficConnector(false, object ? object->getItemID() : NONE_ID, parksCountAsRoads());
}

bool Tile::isParkRoad() const {
    if (!parksCountAsRoads() || !hasANonInfantryGroundObject()) return false;
    const auto* object = getNonInfantryGroundObject();
    return object && object->getItemID() == Structure_Park;
}

bool Tile::parksCountAsRoads() {
    return currentGame && currentGame->getGameInitSettings().getGameOptions().parksCountAsRoads;
}

void Tile::clearTerrain() {
    damage.clear();
    deadUnits.clear();
}

void Tile::setTrack(int direction) {
    // Replay has produced directions outside 0..NUM_ANGLES-1 here. The write then
    // landed past tracksCreationTime, on the damage vector's own pointers, so the
    // corruption only surfaced much later - typically freeing the tile. There is no
    // terrain change to invent for an impossible direction, so drop it.
    if (direction < 0 || direction >= NUM_ANGLES) {
        return;
    }

    if (type == Terrain_Sand || type == Terrain_Dunes || isSpice()) {
        tracksCreationTime[direction] = currentGame->getGameCycleCount();
    }
}

bool Tile::hasActiveTrack(Uint32 gameCycle) const noexcept {
    for (int i = 0; i < NUM_ANGLES; ++i) {
        if (tracksCreationTime[i] != 0 && static_cast<int>(gameCycle - tracksCreationTime[i]) < TRACKSTIME) {
            return true;
        }
    }
    return false;
}

void Tile::selectAllPlayersUnits(int houseID, ObjectBase** lastCheckedObject, ObjectBase** lastSelectedObject) {
    selectFilter(houseID, lastCheckedObject, lastSelectedObject,
        [](ObjectBase* obj) { return  obj->isAUnit() && obj->isRespondable(); });
}


void Tile::selectAllPlayersUnitsOfType(int houseID, int itemID, ObjectBase** lastCheckedObject, ObjectBase** lastSelectedObject) {
    selectFilter(houseID, lastCheckedObject, lastSelectedObject,
        [=](ObjectBase* obj) { return  obj->getItemID() == itemID; });
}

void Tile::unassignAirUnit(Uint32 objectID) {
    assignedAirUnitList.remove(objectID);
    Map::noteObjectReleased(*this);
}

void Tile::unassignNonInfantryGroundObject(Uint32 objectID) {
    // Structure destruction invalidates routes explicitly in ~StructureBase.
    assignedNonInfantryGroundObjectList.remove(objectID);
    Map::noteObjectReleased(*this);
}

void Tile::unassignUndergroundUnit(Uint32 objectID) {
    assignedUndergroundUnitList.remove(objectID);
    Map::noteObjectReleased(*this);
}

void Tile::unassignInfantry(Uint32 objectID, int currentPosition) {
    assignedInfantryList.remove(objectID);
    Map::noteObjectReleased(*this);
}

void Tile::unassignObject(Uint32 objectID) {
    if (hasInfantry()) unassignInfantry(objectID, -1);
    if (hasAnUndergroundUnit()) unassignUndergroundUnit(objectID);
    if (hasANonInfantryGroundObject()) unassignNonInfantryGroundObject(objectID);
    if (hasAnAirUnit()) unassignAirUnit(objectID);
}


void Tile::setType(int newType) {
    if (currentGameMap && (type==Terrain_Mountain)!=(newType==Terrain_Mountain)) {
        currentGameMap->invalidateTerrainConnectivity();
        currentGameMap->incrementPathingRevision();
    }
    type = newType;
    destroyedStructureTile = DestroyedStructure_None;

    if (isThinSpiceTerrain(type)) {
        spice = currentGame->randomGen.rand(RANDOMSPICEMIN, RANDOMSPICEMAX)
            * (currentGame->usesRazorUnitRules() ? 6 : 1);
    }
    else if (isThickSpiceTerrain(type)) {
        spice = currentGame->randomGen.rand(RANDOMTHICKSPICEMIN, RANDOMTHICKSPICEMAX)
            * (currentGame->usesRazorUnitRules() ? 6 : 1);
    }
    else if (type == Terrain_Dunes) {
    }
    else {
        spice = 0;

        if (isRock()) {
            sandRegion = NONE_ID;
            if (hasAnUndergroundUnit()) {
                // destroy() unassigns every copy of the id: visit a snapshot (see squash()).
                const std::vector<Uint32> occupants(assignedUndergroundUnitList.begin(), assignedUndergroundUnitList.end());
                for (const Uint32 id : occupants) {
                    ObjectBase* current = currentGame->getObjectManager().getObject(id);
                    if(current == nullptr)
                        continue;

                    unassignUndergroundUnit(current->getObjectID());
                    current->destroy();
                }
            }

            if (type == Terrain_Mountain) {
                if (hasANonInfantryGroundObject()) {
                    // destroy() unassigns every copy of the id: visit a snapshot (see squash()).
                    const std::vector<Uint32> occupants(assignedNonInfantryGroundObjectList.begin(), assignedNonInfantryGroundObjectList.end());
                    for (const Uint32 id : occupants) {
                        ObjectBase* current = currentGame->getObjectManager().getObject(id);
                        if(current == nullptr)
                            continue;

                        unassignNonInfantryGroundObject(current->getObjectID());
                        current->destroy();
                    }
                }
            }
        }
    }
    Map::noteSpiceChanged(*this);

    currentGameMap->for_each(location.x, location.y, location.x + 4, location.y + 4, [](Tile &t) { t.clearTerrain(); });
}


void Tile::squash(UnitBase* crusher) const {
    if (!hasInfantry()) return;

    // A crushed unit's destroy() unassigns every copy of its id from the map, which may free
    // the node a live iterator points at: visit a snapshot. A unit already destroyed earlier
    // in the walk is no longer in the object manager and is skipped.
    const std::vector<Uint32> victims(assignedInfantryList.begin(), assignedInfantryList.end());
    for (const Uint32 id : victims) {
        InfantryBase* current = static_cast<InfantryBase*>(currentGame->getObjectManager().getObject(id));
        if(current == nullptr)
            continue;

        if(InfantryBalance::deathObserver && current->getHealth() > 0)
            InfantryBalance::deathObserver(current->getObjectID(), current->getOwner()->getHouseID(),
                current->getItemID(), InfantryBalance::DeathCause::Crushed);
        AchievementEvents::crushed(current, crusher);
        current->squash();
    }
}


int Tile::getInfantryTeam() const {
    int team = INVALID;
    if (hasInfantry())
        team = getInfantry()->getOwner()->getTeamID();
    return team;
}


FixPoint Tile::harvestSpice(FixPoint amount) {
    const auto oldSpice = spice;

    if ((spice - amount) >= 0) {
        spice -= amount;
    }
    else {
        spice = 0;
    }
    Map::noteSpiceChanged(*this);

    const FixPoint thickThreshold = RANDOMTHICKSPICEMIN * (currentGame->usesRazorUnitRules() ? 6 : 1);
    if (oldSpice >= thickThreshold && spice < thickThreshold) {
        if(currentGame->usesRazorUnitRules()) setSpice(spice);
        else setType(getThinSpiceTerrain(type));
    }

    if (oldSpice > 0 && spice == 0) {
        setType(Terrain_Sand);
    }

    return (oldSpice - spice);
}


void Tile::setSpice(FixPoint newSpice) {
    const int previousType = type;
    if (newSpice <= 0) {
        type = Terrain_Sand;
    }
    else if (newSpice >= RANDOMTHICKSPICEMIN * (currentGame->usesRazorUnitRules() ? 6 : 1)) {
        type = getThickSpiceTerrain(type);
    }
    else {
        type = getThinSpiceTerrain(type);
    }
    spice = newSpice;
    Map::noteSpiceChanged(*this);
    if(currentGame->usesRazorUnitRules() && previousType != type)
        currentGameMap->for_each(location.x, location.y, location.x + 4, location.y + 4,
                                [](Tile& tile) { tile.clearTerrain(); });
}


AirUnit* Tile::getAirUnit() const {
    return dynamic_cast<AirUnit*>(currentGame->getObjectManager().getObject(assignedAirUnitList.front()));
}

ObjectBase* Tile::getGroundObject() const {
    if (hasANonInfantryGroundObject())
        return getNonInfantryGroundObject();
    else if (hasInfantry())
        return getInfantry();
    else
        return nullptr;
}

InfantryBase* Tile::getInfantry() const {
    return dynamic_cast<InfantryBase*>(currentGame->getObjectManager().getObject(assignedInfantryList.front()));
}

ObjectBase* Tile::getNonInfantryGroundObject() const {
    if (assignedNonInfantryGroundObjectList.empty()) return nullptr;
    return currentGame->getObjectManager().getObject(assignedNonInfantryGroundObjectList.front());
}

UnitBase* Tile::getUndergroundUnit() const {
    return dynamic_cast<UnitBase*>(currentGame->getObjectManager().getObject(assignedUndergroundUnitList.front()));
}


/*ObjectBase* Tile::getInfantry(int i)
{
    int count;
    InfantryBase* infantry;
    assignedInfantry.reset();
    while (assignedInfantry.currentNotNull())
    {
        ((InfantryBase*)assignedInfantry.getCurrent())->squash();
        assignedInfantry.nextLink();
    }
    return assignedInfantry.removeElement();
}*/


ObjectBase* Tile::getObject() const {
    ObjectBase* temp = nullptr;
    if (hasAnAirUnit())
        temp = getAirUnit();
    else if (hasANonInfantryGroundObject())
        temp = getNonInfantryGroundObject();
    else if (hasInfantry())
        temp = getInfantry();
    else if (hasAnUndergroundUnit())
        temp = getUndergroundUnit();
    return temp;
}


ObjectBase* Tile::getObjectAt(int x, int y) const {
    ObjectBase* pObject = nullptr;
    if (hasAnAirUnit()) {
        pObject = getAirUnit();
    }
    else if (hasANonInfantryGroundObject()) {
        pObject = getNonInfantryGroundObject();
    }
    else if (hasInfantry()) {
        auto closestDistance = FixPt_MAX;
        const Coord atPos(x, y);

        for (const auto objectID : assignedInfantryList) {
            const auto pInfantry = dynamic_cast<InfantryBase*>(currentGame->getObjectManager().getObject(objectID));
            if (pInfantry == nullptr) {
                continue;
            }

            const auto centerPoint = pInfantry->getCenterPoint();
            const auto distance = distanceFrom(atPos, centerPoint);
            if (distance < closestDistance) {
                closestDistance = distance;
                pObject = pInfantry;
            }
        }
    }
    else if (hasAnUndergroundUnit()) {
        pObject = getUndergroundUnit();
    }

    return pObject;
}


ObjectBase* Tile::getObjectWithID(Uint32 objectID) const {
    for (Uint32 curObjectID : assignedInfantryList) {
        if (curObjectID == objectID) {
            return currentGame->getObjectManager().getObject(curObjectID);
        }
    }

    for (Uint32 curObjectID : assignedNonInfantryGroundObjectList) {
        if (curObjectID == objectID) {
            return currentGame->getObjectManager().getObject(curObjectID);
        }
    }

    for (Uint32 curObjectID : assignedUndergroundUnitList) {
        if (curObjectID == objectID) {
            return currentGame->getObjectManager().getObject(curObjectID);
        }
    }
    for (Uint32 curObjectID : assignedAirUnitList) {
        if (curObjectID == objectID) {
            return currentGame->getObjectManager().getObject(curObjectID);
        }
    }

    return nullptr;
}

void Tile::triggerSpiceBloom(House* pTrigger) {
    if (!isSpiceBloom()) return;
    AchievementEvents::bloom(pTrigger);
    // Diagnostic only: which house set the bloom off (docs/ai-scenario-matrix.md,
    // "Spice bloom harvest"). A no-op unless decision telemetry is enabled.
    AITelemetry::log().account(pTrigger->getHouseID(), "spice_bloom_burst", int64_t{1} << 32);

    const int bloomType = type;
    std::pair<int, int> generatedSpiceTerrain;
    if(bloomType == Terrain_GreenSpiceBloom) {
        generatedSpiceTerrain = std::make_pair(Terrain_GreenSpice, Terrain_ThickGreenSpice);
    } else if(bloomType == Terrain_RedSpiceBloom) {
        generatedSpiceTerrain = std::make_pair(Terrain_RedSpice, Terrain_ThickRedSpice);
    } else if(bloomType == Terrain_PaleLilacSpiceBloom) {
        generatedSpiceTerrain = std::make_pair(Terrain_PaleLilacSpice, Terrain_ThickPaleLilacSpice);
    } else if(bloomType == Terrain_WhiteSpiceBloom) {
        generatedSpiceTerrain = std::make_pair(Terrain_WhiteSpice, Terrain_ThickWhiteSpice);
    } else {
        generatedSpiceTerrain = currentGameMap->chooseGeneratedSpiceTerrain();
    }

    //a spice bloom
    soundPlayer->playSoundAt(Sound_Bloom, getLocation());
    screenborder->shakeScreen(18);
    if (pTrigger == pLocalHouse) {
        soundPlayer->playVoice(BloomLocated, pLocalHouse->getHouseID());
    }

    setType(generatedSpiceTerrain.first); // Set this tile to spice first
    currentGameMap->createSpiceField(location, 5, false, generatedSpiceTerrain.first, generatedSpiceTerrain.second);

    const auto realLocation = location * TILESIZE + Coord(TILESIZE / 2, TILESIZE / 2);

    if (damage.size() < DAMAGE_PER_TILE) {
        DAMAGETYPE newDamage;
        newDamage.tile = SandDamage1;
        newDamage.damageType = Terrain_SandDamage;
        newDamage.realPos = realLocation;

        damage.push_back(newDamage);
    }

    currentGame->getExplosionList().push_back(new Explosion(Explosion_SpiceBloom, realLocation, pTrigger->getHouseID()));
}

void Tile::triggerSpecialBloom(House* pTrigger) {
    if (!isSpecialBloom()) return;
    // A worm or crime trooper stopping here is not a finder: the Natives take no credits or
    // units, so the bloom stays for a player house to set off.
    if (pTrigger->isNatives()) return;

    setType(Terrain_Sand);

    switch (currentGame->randomGen.rand(0, 3)) {
        case 0: {
            // the player gets an randomly choosen amount of credits between 150 and 400
            pTrigger->addCredits(currentGame->randomGen.rand(150, 400), false);
        } break;

        case 1: {
            // The house gets a Trike for free. It spawns beside the special bloom.
            auto pNewUnit = pTrigger->createUnit(Unit_Trike);
            if (pNewUnit != nullptr) {
                const auto spot = currentGameMap->findDeploySpot(pNewUnit, location, currentGame->randomGen);
                pNewUnit->deploy(spot);
            }
        } break;

        case 2: {
            // One of the AI players on the map (one that has at least one unit) gets a Trike for free. It spawns beside the special bloom.
            // Player houses only: the Natives own units but are never a beneficiary.
            int numCandidates = 0;
            for (int i = 0; i < NUM_PLAYER_HOUSES; i++) {
                const auto pHouse = currentGame->getHouse(i);
                if (pHouse != nullptr && pHouse->getTeamID() != pTrigger->getTeamID() && pHouse->getNumUnits() > 0) {
                    numCandidates++;
                }
            }

            if (numCandidates == 0) {
                break;
            }

            int candidate = currentGame->randomGen.rand(0, numCandidates - 1);

            House* pEnemyHouse = nullptr;
            for (int i = 0; i < NUM_PLAYER_HOUSES; i++) {
                const auto pHouse = currentGame->getHouse(i);
                if (pHouse != nullptr && pHouse->getTeamID() != pTrigger->getTeamID() && pHouse->getNumUnits() > 0) {
                    if (candidate == 0) {
                        pEnemyHouse = pHouse;
                        break;
                    }
                    candidate--;
                }
            }

            if(pEnemyHouse) {
                const auto pNewUnit = pEnemyHouse->createUnit(Unit_Trike);
                if (pNewUnit != nullptr) {
                    const auto spot = currentGameMap->findDeploySpot(pNewUnit, location, currentGame->randomGen);
                    pNewUnit->deploy(spot);
                }
            }

        } break;

        case 3:
        default: {
            // One of the AI players on the map (one that has at least one unit) gets an Infantry unit (3 Soldiers) for free. The spawn beside the special bloom.
            // Player houses only: the Natives own units but are never a beneficiary.
            int numCandidates = 0;
            for (int i = 0; i < NUM_PLAYER_HOUSES; i++) {
                const auto pHouse = currentGame->getHouse(i);
                if (pHouse != nullptr && pHouse->getTeamID() != pTrigger->getTeamID() && pHouse->getNumUnits() > 0) {
                    numCandidates++;
                }
            }

            if (numCandidates == 0) {
                break;
            }

            int candidate = currentGame->randomGen.rand(0, numCandidates - 1);

            House* pEnemyHouse = nullptr;
            for (int i = 0; i < NUM_PLAYER_HOUSES; i++) {
                const auto pHouse = currentGame->getHouse(i);
                if (pHouse != nullptr && pHouse->getTeamID() != pTrigger->getTeamID() && pHouse->getNumUnits() > 0) {
                    if (candidate == 0) {
                        pEnemyHouse = pHouse;
                        break;
                    }
                    candidate--;
                }
            }

            if(pEnemyHouse) {
                for (int i = 0; i < 3; i++) {
                    const auto pNewUnit = pEnemyHouse->createUnit(Unit_Soldier);
                    if (pNewUnit != nullptr) {
                        const auto spot = currentGameMap->findDeploySpot(pNewUnit, location, currentGame->randomGen);
                        pNewUnit->deploy(spot);
                    }
                }
            }
        } break;
    }
}

bool Tile::hasAStructure() const {
    if (!hasANonInfantryGroundObject()) {
        return false;
    }

    const auto pObject = currentGame->getObjectManager().getObject(assignedNonInfantryGroundObjectList.front());
    return ((pObject != nullptr) && pObject->isAStructure());
}

bool Tile::isExploredByTeam(int teamID) const {
    for (auto h = 0; h < NUM_HOUSES; h++) {
        const auto* pHouse = currentGame->getHouse(h);
        if ((pHouse != nullptr) && (pHouse->getTeamID() == teamID)) {
            if(isExploredByHouse(h)) {
                return true;
            }
        }
    }
    return false;
}

bool Tile::isFoggedByHouse(int houseID) const noexcept {
    if (debug)
        return false;

    if (currentGame->getGameInitSettings().getGameOptions().fogOfWar == false) {
        return false;
    }

    return (currentGame->getGameCycleCount() - lastAccess[houseID]) >= FOGTIME;
}

bool Tile::isFoggedByTeam(int teamID) const noexcept {
    if (debug)
        return false;

    if (currentGame->getGameInitSettings().getGameOptions().fogOfWar == false) {
        return false;
    }

    for (auto h = 0; h < NUM_HOUSES; h++) {
        const auto* pHouse = currentGame->getHouse(h);
        if ((pHouse != nullptr) && (pHouse->getTeamID() == teamID)) {
            if((currentGame->getGameCycleCount() - lastAccess[h]) < FOGTIME) {
                return false;
            }
        }
    }

    return true;
}

Uint32 Tile::getRadarColor(House* pHouse, bool radar) {
    // An observer's radar shows every house in its own colour, reading the live owner rather
    // than pHouse's exploration. This is a colour lookup only: no explored or fog bit is read
    // to decide it and none is written.
    if(currentGame->isObserving()) {
        const auto* object=getObject();
        if(!object) return getColorByTerrainType(getType());
        if(object->getItemID()==Unit_Sandworm) return COLOR_WHITE;
        return getHouseRadarColor(static_cast<HOUSETYPE>(object->getOwner()->getHouseID()));
    }
    if (!isExploredByTeam(pHouse->getTeamID()) && !debug) {
        return COLOR_BLACK;
    }

    if (isFoggedByTeam(pHouse->getTeamID()) && radar) {
        return fogColor;
    }

    auto pObject = getObject();
    if (pObject != nullptr) {
        Uint32 color;

        if (pObject->getItemID() == Unit_Sandworm) {
            color = COLOR_WHITE;
        }
        else {
            const int ownerHouseID = pObject->getOwner()->getHouseID();
            if(ownerHouseID >= 0 && ownerHouseID < NUM_HOUSES) {
                color = getHouseRadarColor(static_cast<HOUSETYPE>(ownerHouseID));
            } else {
                color = COLOR_BLACK;
            }
        }

        if (pObject->isAUnit()) {
            fogColor = getColorByTerrainType(getType());
        }
        else {
            fogColor = color;
        }

        // units and structures of the enemy are not visible if no radar
        if (!radar && !debug && (pObject->getOwner()->getTeamID() != pHouse->getTeamID())) {
            return COLOR_BLACK;
        }

        return color;
    }

    fogColor = getColorByTerrainType(getType());

    if (!radar && !debug) {
        return COLOR_BLACK;
    }

    return fogColor;
}

namespace {
/// Is this tile (or the edge of the map) in the spice family of \a terrainType?
bool sameSpiceAt(int x, int y, int terrainType) {
    return !currentGameMap->tileExists(x, y) || isSameSpiceFamily(currentGameMap->getTile(x, y)->getType(), terrainType);
}

/// Is this tile (or the edge of the map) drawn as the thick spice \a thickType? One beside anything
/// but spice is drawn thin (Tile::getTerrainTile), so its thick neighbours need an edge towards it.
bool drawnAsThickSpice(int x, int y, int thickType) {
    if(!currentGameMap->tileExists(x, y)) return true;
    return currentGameMap->getTile(x, y)->getType() == thickType
        && sameSpiceAt(x, y - 1, thickType) && sameSpiceAt(x + 1, y, thickType)
        && sameSpiceAt(x, y + 1, thickType) && sameSpiceAt(x - 1, y, thickType);
}
}

int Tile::getDrawnMegaDriveMetatile() const {
    const int metatile = currentGameMap->getMegaDriveMetatile(location.x, location.y, type);
    if(metatile < 0 || !isSpice()) return metatile;
    // The authored edges fit the authored neighbours. Once spice has gone or grown nearby, the edge
    // has to follow the neighbours; whether a neighbour is drawn thick depends on its own ones.
    const int reach = isThickSpice() ? 2 : 1;
    for(int dy = -reach; dy <= reach; ++dy) {
        const int width = reach - std::abs(dy);
        for(int dx = -width; dx <= width; ++dx) {
            const int authored = currentGameMap->getMegaDriveInitialTerrain(location.x + dx, location.y + dy);
            if(authored < 0) continue;
            const int current = currentGameMap->getTile(location.x + dx, location.y + dy)->getType();
            if(authored != current && (isSpiceTerrain(authored) || isSpiceTerrain(current))) return -1;
        }
    }
    return metatile;
}

int Tile::getTerrainTile() const {
    int terrainType = static_cast<int>(type);
    if (isThickSpiceTerrain(terrainType)) {
        // check if we are surrounded by spice/thick spice
        bool up = (currentGameMap->tileExists(location.x, location.y - 1) == false) || isSameSpiceFamily(currentGameMap->getTile(location.x, location.y - 1)->getType(), terrainType);
        bool right = (currentGameMap->tileExists(location.x + 1, location.y) == false) || isSameSpiceFamily(currentGameMap->getTile(location.x + 1, location.y)->getType(), terrainType);
        bool down = (currentGameMap->tileExists(location.x, location.y + 1) == false) || isSameSpiceFamily(currentGameMap->getTile(location.x, location.y + 1)->getType(), terrainType);
        bool left = (currentGameMap->tileExists(location.x - 1, location.y) == false) || isSameSpiceFamily(currentGameMap->getTile(location.x - 1, location.y)->getType(), terrainType);

        if (!up || !right || !down || !left) {
            // to avoid graphical glitches (there is no tile for thick spice next to a non-spice tile) we draw this tile as normal spice
            terrainType = getThinSpiceTerrain(terrainType);
        }
    }

    switch (terrainType) {
    case Terrain_Slab: {
        return TerrainTile_Slab;
    } break;

    case Terrain_Sand: {
        return TerrainTile_Sand;
    } break;

    case Terrain_Rock: {
        // determine which surrounding tiles are rock
        bool up = (currentGameMap->tileExists(location.x, location.y - 1) == false) || (currentGameMap->getTile(location.x, location.y - 1)->isRock() == true);
        bool right = (currentGameMap->tileExists(location.x + 1, location.y) == false) || (currentGameMap->getTile(location.x + 1, location.y)->isRock() == true);
        bool down = (currentGameMap->tileExists(location.x, location.y + 1) == false) || (currentGameMap->getTile(location.x, location.y + 1)->isRock() == true);
        bool left = (currentGameMap->tileExists(location.x - 1, location.y) == false) || (currentGameMap->getTile(location.x - 1, location.y)->isRock() == true);

        return TerrainTile_Rock + (((int)up) | (right << 1) | (down << 2) | (left << 3));
    } break;

    case Terrain_Dunes: {
        // determine which surrounding tiles are dunes
        bool up = (currentGameMap->tileExists(location.x, location.y - 1) == false) || (currentGameMap->getTile(location.x, location.y - 1)->getType() == Terrain_Dunes);
        bool right = (currentGameMap->tileExists(location.x + 1, location.y) == false) || (currentGameMap->getTile(location.x + 1, location.y)->getType() == Terrain_Dunes);
        bool down = (currentGameMap->tileExists(location.x, location.y + 1) == false) || (currentGameMap->getTile(location.x, location.y + 1)->getType() == Terrain_Dunes);
        bool left = (currentGameMap->tileExists(location.x - 1, location.y) == false) || (currentGameMap->getTile(location.x - 1, location.y)->getType() == Terrain_Dunes);

        return TerrainTile_Dunes + (((int)up) | (right << 1) | (down << 2) | (left << 3));
    } break;

    case Terrain_Mountain: {
        // determine which surrounding tiles are mountains
        bool up = (currentGameMap->tileExists(location.x, location.y - 1) == false) || (currentGameMap->getTile(location.x, location.y - 1)->isMountain() == true);
        bool right = (currentGameMap->tileExists(location.x + 1, location.y) == false) || (currentGameMap->getTile(location.x + 1, location.y)->isMountain() == true);
        bool down = (currentGameMap->tileExists(location.x, location.y + 1) == false) || (currentGameMap->getTile(location.x, location.y + 1)->isMountain() == true);
        bool left = (currentGameMap->tileExists(location.x - 1, location.y) == false) || (currentGameMap->getTile(location.x - 1, location.y)->isMountain() == true);

        return TerrainTile_Mountain + (((int)up) | (right << 1) | (down << 2) | (left << 3));
    } break;

    case Terrain_Spice:
    case Terrain_GreenSpice:
    case Terrain_RedSpice:
    case Terrain_PaleLilacSpice:
    case Terrain_WhiteSpice: {
        // determine which surrounding tiles are spice
        bool up = (currentGameMap->tileExists(location.x, location.y - 1) == false) || isSameSpiceFamily(currentGameMap->getTile(location.x, location.y - 1)->getType(), terrainType);
        bool right = (currentGameMap->tileExists(location.x + 1, location.y) == false) || isSameSpiceFamily(currentGameMap->getTile(location.x + 1, location.y)->getType(), terrainType);
        bool down = (currentGameMap->tileExists(location.x, location.y + 1) == false) || isSameSpiceFamily(currentGameMap->getTile(location.x, location.y + 1)->getType(), terrainType);
        bool left = (currentGameMap->tileExists(location.x - 1, location.y) == false) || isSameSpiceFamily(currentGameMap->getTile(location.x - 1, location.y)->getType(), terrainType);

        return TerrainTile_Spice + (((int)up) | (right << 1) | (down << 2) | (left << 3));
    } break;

    case Terrain_ThickSpice:
    case Terrain_ThickGreenSpice:
    case Terrain_ThickRedSpice:
    case Terrain_ThickPaleLilacSpice:
    case Terrain_ThickWhiteSpice: {
        // determine which surrounding tiles are thick spice
        const bool up = drawnAsThickSpice(location.x, location.y - 1, terrainType);
        const bool right = drawnAsThickSpice(location.x + 1, location.y, terrainType);
        const bool down = drawnAsThickSpice(location.x, location.y + 1, terrainType);
        const bool left = drawnAsThickSpice(location.x - 1, location.y, terrainType);

        return TerrainTile_ThickSpice + (((int)up) | (right << 1) | (down << 2) | (left << 3));
    } break;

    case Terrain_SpiceBloom:
    case Terrain_GreenSpiceBloom:
    case Terrain_RedSpiceBloom:
    case Terrain_PaleLilacSpiceBloom:
    case Terrain_WhiteSpiceBloom: {
        return TerrainTile_SpiceBloom;
    } break;

    case Terrain_SpecialBloom: {
        return TerrainTile_SpecialBloom;
    } break;

    default: {
        THROW(std::runtime_error, "Tile::getTerrainTile(): Invalid terrain type");
    } break;
    }
}

int Tile::getHideTile(int teamID) const {
    // are all surrounding tiles explored?
    if (((currentGameMap->tileExists(location.x, location.y - 1) == false) || (currentGameMap->getTile(location.x, location.y - 1)->isExploredByTeam(teamID) == true))
        && ((currentGameMap->tileExists(location.x + 1, location.y) == false) || (currentGameMap->getTile(location.x + 1, location.y)->isExploredByTeam(teamID) == true))
        && ((currentGameMap->tileExists(location.x, location.y + 1) == false) || (currentGameMap->getTile(location.x, location.y + 1)->isExploredByTeam(teamID) == true))
        && ((currentGameMap->tileExists(location.x - 1, location.y) == false) || (currentGameMap->getTile(location.x - 1, location.y)->isExploredByTeam(teamID) == true))) {
        return 0;
    }

    // determine what tiles are unexplored
    bool up = (currentGameMap->tileExists(location.x, location.y - 1) == false) || (currentGameMap->getTile(location.x, location.y - 1)->isExploredByTeam(teamID) == false);
    bool right = (currentGameMap->tileExists(location.x + 1, location.y) == false) || (currentGameMap->getTile(location.x + 1, location.y)->isExploredByTeam(teamID) == false);
    bool down = (currentGameMap->tileExists(location.x, location.y + 1) == false) || (currentGameMap->getTile(location.x, location.y + 1)->isExploredByTeam(teamID) == false);
    bool left = (currentGameMap->tileExists(location.x - 1, location.y) == false) || (currentGameMap->getTile(location.x - 1, location.y)->isExploredByTeam(teamID) == false);

    return (((int)up) | (right << 1) | (down << 2) | (left << 3));
}

int Tile::getFogTile(int teamID) const {
    // are all surrounding tiles fogged?
    if (((currentGameMap->tileExists(location.x, location.y - 1) == false) || (currentGameMap->getTile(location.x, location.y - 1)->isFoggedByTeam(teamID) == false))
        && ((currentGameMap->tileExists(location.x + 1, location.y) == false) || (currentGameMap->getTile(location.x + 1, location.y)->isFoggedByTeam(teamID) == false))
        && ((currentGameMap->tileExists(location.x, location.y + 1) == false) || (currentGameMap->getTile(location.x, location.y + 1)->isFoggedByTeam(teamID) == false))
        && ((currentGameMap->tileExists(location.x - 1, location.y) == false) || (currentGameMap->getTile(location.x - 1, location.y)->isFoggedByTeam(teamID) == false))) {
        return 0;
    }

    // determine what tiles are fogged
    bool up = (currentGameMap->tileExists(location.x, location.y - 1) == false) || (currentGameMap->getTile(location.x, location.y - 1)->isFoggedByTeam(teamID) == true);
    bool right = (currentGameMap->tileExists(location.x + 1, location.y) == false) || (currentGameMap->getTile(location.x + 1, location.y)->isFoggedByTeam(teamID) == true);
    bool down = (currentGameMap->tileExists(location.x, location.y + 1) == false) || (currentGameMap->getTile(location.x, location.y + 1)->isFoggedByTeam(teamID) == true);
    bool left = (currentGameMap->tileExists(location.x - 1, location.y) == false) || (currentGameMap->getTile(location.x - 1, location.y)->isFoggedByTeam(teamID) == true);

    return (((int)up) | (right << 1) | (down << 2) | (left << 3));
}

template<typename Pred>
void Tile::selectFilter(int houseID, ObjectBase** lastCheckedObject, ObjectBase** lastSelectedObject, Pred&& predicate)
{
    auto changed = false;
    ObjectBase* obj = nullptr;
    ObjectBase* last_selected = nullptr;

    const auto selectUnit = [&](Uint32 objectID) {
                                obj = currentGame->getObjectManager().getObject(objectID);

                                if (obj->isSelected()
                                    || (!currentGame->isObserving()
                                        && !currentGame->canPlayerControlHouse(currentGame->getHouse(houseID), obj->getOwner())))
                                    return;

                                if (!predicate(obj))
                                    return;

                                obj->setSelected(true);

                                if (currentGame->getSelectedList().insert(obj->getObjectID()).second)
                                    changed = true;

                                last_selected = obj;
                            };

    std::for_each(  assignedInfantryList.begin(),
                    assignedInfantryList.end(),
                    selectUnit);

    std::for_each(  assignedNonInfantryGroundObjectList.begin(),
                    assignedNonInfantryGroundObjectList.end(),
                    selectUnit);

    std::for_each(  assignedUndergroundUnitList.begin(),
                    assignedUndergroundUnitList.end(),
                    selectUnit);

    std::for_each(  assignedAirUnitList.begin(),
                    assignedAirUnitList.end(),
                    selectUnit);

    if (changed)
        currentGame->selectionChanged();

    if (obj)
        *lastCheckedObject = obj;

    if (last_selected)
        *lastSelectedObject = last_selected;
}
