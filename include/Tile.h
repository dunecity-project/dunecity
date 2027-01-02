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

#ifndef TILE_H
#define TILE_H

#include <DataTypes.h>
#include <mmath.h>
#include <data.h>
#include <dunecity/CityConstants.h>

#include <misc/InputStream.h>
#include <misc/OutputStream.h>
#include <fixmath/FixPoint.h>

#include <forward_list>
#include <iterator>
#include <vector>
#include <algorithm>

#define DAMAGE_PER_TILE 5


// forward declarations
class House;
class ObjectBase;
class UnitBase;
class AirUnit;
class InfantryBase;


enum deadUnitEnum {
    DeadUnit_Infantry = 1,
    DeadUnit_Infantry_Squashed1 = 2,
    DeadUnit_Infantry_Squashed2 = 3,
    DeadUnit_Carrall = 4,
    DeadUnit_Ornithopter = 5,
    DeadUnit_EliteOrnithopter = 6
};

typedef struct
{
    Uint32 damageType;
    int tile;
    Coord realPos;
} DAMAGETYPE;

typedef struct DEADUNITTYPE
{
    Coord   realPos;
    Sint16  timer;
    Uint8   type;
    Uint8   house;
    bool    onSand;
    Uint32  dune2rVisualToken = 0; // Local cosmetic identity; intentionally not saved.
} DEADUNITTYPE;

enum destroyedStructureEnum {
    DestroyedStructure_None             = -1,
    DestroyedStructure_Wall             = 0,
    Destroyed1x1Structure               = 1,

    Destroyed3x3Structure_TopLeft       = 2,
    Destroyed3x3Structure_TopCenter     = 3,
    Destroyed3x3Structure_TopRight      = 4,
    Destroyed3x3Structure_CenterLeft    = 5,
    Destroyed3x3Structure_CenterCenter  = 6,
    Destroyed3x3Structure_CenterRight   = 7,
    Destroyed3x3Structure_BottomLeft    = 8,
    Destroyed3x3Structure_BottomCenter  = 9,
    Destroyed3x3Structure_BottomRight   = 10,

    Destroyed3x2Structure_TopLeft       = 5,
    Destroyed3x2Structure_TopCenter     = 6,
    Destroyed3x2Structure_TopRight      = 7,
    Destroyed3x2Structure_BottomLeft    = 8,
    Destroyed3x2Structure_BottomCenter  = 9,
    Destroyed3x2Structure_BottomRight   = 10,

    Destroyed2x2Structure_TopLeft       = 1,
    Destroyed2x2Structure_TopRight      = 11,
    Destroyed2x2Structure_BottomLeft    = 12,
    Destroyed2x2Structure_BottomRight   = 13
};


class Tile;

struct GroundTileDraw {
    Tile* tile;
    int xPos;
    int yPos;
    int tileIndex;
};

struct GroundRenderLists {
    std::vector<GroundTileDraw> specialTerrain;
    std::vector<GroundTileDraw> enhancedTerrain;
    std::vector<GroundTileDraw> roads;
    std::vector<GroundTileDraw> destroyedStructures;
    std::vector<GroundTileDraw> tracks;
    std::vector<GroundTileDraw> rockDamage;
    std::vector<GroundTileDraw> sandDamage;
    std::vector<GroundTileDraw> cityZones;
    std::vector<Tile*> nonInfantryTiles;
    std::vector<Tile*> undergroundTiles;
    std::vector<Tile*> deadUnitTiles;
    std::vector<Tile*> infantryTiles;
    std::vector<Tile*> airUnitTiles;
    std::vector<Tile*> occupiedTiles;

    void clear() {
        specialTerrain.clear();
        enhancedTerrain.clear();
        roads.clear();
        destroyedStructures.clear();
        tracks.clear();
        rockDamage.clear();
        sandDamage.clear();
        cityZones.clear();
        nonInfantryTiles.clear();
        undergroundTiles.clear();
        deadUnitTiles.clear();
        infantryTiles.clear();
        airUnitTiles.clear();
        occupiedTiles.clear();
    }
};

class Tile
{
public:

    typedef enum {
        Terrain_RockDamage,
        Terrain_SandDamage
    } TerrainDamage_enum;

    typedef enum {
        SandDamage1 = 0,
        SandDamage2 = 1,
        SandDamage3 = 2,
        SandDamage4 = 3
    } SANDDAMAGETYPE;

    typedef enum {
        RockDamage1 = 0,
        RockDamage2 = 1
    } ROCKDAMAGETYPE;

    typedef enum {
        TerrainTile_SlabHalfDestroyed   = 0x00,
        TerrainTile_SlabDestroyed       = 0x01,
        TerrainTile_Slab                = 0x02,

        TerrainTile_Sand                = 0x03,

        TerrainTile_Rock                = 0x04,
        TerrainTile_RockIsland          = TerrainTile_Rock + 0x00,
        TerrainTile_RockUp              = TerrainTile_Rock + 0x01,
        TerrainTile_RockRight           = TerrainTile_Rock + 0x02,
        TerrainTile_RockUpRight         = TerrainTile_Rock + 0x03,
        TerrainTile_RockDown            = TerrainTile_Rock + 0x04,
        TerrainTile_RockUpDown          = TerrainTile_Rock + 0x05,
        TerrainTile_RockDownRight       = TerrainTile_Rock + 0x06,
        TerrainTile_RockNotLeft         = TerrainTile_Rock + 0x07,
        TerrainTile_RockLeft            = TerrainTile_Rock + 0x08,
        TerrainTile_RockUpLeft          = TerrainTile_Rock + 0x09,
        TerrainTile_RockLeftRight       = TerrainTile_Rock + 0x0A,
        TerrainTile_RockNotDown         = TerrainTile_Rock + 0x0B,
        TerrainTile_RockDownLeft        = TerrainTile_Rock + 0x0C,
        TerrainTile_RockNotRight        = TerrainTile_Rock + 0x0D,
        TerrainTile_RockNotUp           = TerrainTile_Rock + 0x0E,
        TerrainTile_RockFull            = TerrainTile_Rock + 0x0F,

        TerrainTile_Dunes               = 0x14,
        TerrainTile_DunesIsland         = TerrainTile_Dunes + 0x00,
        TerrainTile_DunesUp             = TerrainTile_Dunes + 0x01,
        TerrainTile_DunesRight          = TerrainTile_Dunes + 0x02,
        TerrainTile_DunesUpRight        = TerrainTile_Dunes + 0x03,
        TerrainTile_DunesDown           = TerrainTile_Dunes + 0x04,
        TerrainTile_DunesUpDown         = TerrainTile_Dunes + 0x05,
        TerrainTile_DunesDownRight      = TerrainTile_Dunes + 0x06,
        TerrainTile_DunesNotLeft        = TerrainTile_Dunes + 0x07,
        TerrainTile_DunesLeft           = TerrainTile_Dunes + 0x08,
        TerrainTile_DunesUpLeft         = TerrainTile_Dunes + 0x09,
        TerrainTile_DunesLeftRight      = TerrainTile_Dunes + 0x0A,
        TerrainTile_DunesNotDown        = TerrainTile_Dunes + 0x0B,
        TerrainTile_DunesDownLeft       = TerrainTile_Dunes + 0x0C,
        TerrainTile_DunesNotRight       = TerrainTile_Dunes + 0x0D,
        TerrainTile_DunesNotUp          = TerrainTile_Dunes + 0x0E,
        TerrainTile_DunesFull           = TerrainTile_Dunes + 0x0F,

        TerrainTile_Mountain            = 0x24,
        TerrainTile_MountainIsland      = TerrainTile_Mountain + 0x00,
        TerrainTile_MountainUp          = TerrainTile_Mountain + 0x01,
        TerrainTile_MountainRight       = TerrainTile_Mountain + 0x02,
        TerrainTile_MountainUpRight     = TerrainTile_Mountain + 0x03,
        TerrainTile_MountainDown        = TerrainTile_Mountain + 0x04,
        TerrainTile_MountainUpDown      = TerrainTile_Mountain + 0x05,
        TerrainTile_MountainDownRight   = TerrainTile_Mountain + 0x06,
        TerrainTile_MountainNotLeft     = TerrainTile_Mountain + 0x07,
        TerrainTile_MountainLeft        = TerrainTile_Mountain + 0x08,
        TerrainTile_MountainUpLeft      = TerrainTile_Mountain + 0x09,
        TerrainTile_MountainLeftRight   = TerrainTile_Mountain + 0x0A,
        TerrainTile_MountainNotDown     = TerrainTile_Mountain + 0x0B,
        TerrainTile_MountainDownLeft    = TerrainTile_Mountain + 0x0C,
        TerrainTile_MountainNotRight    = TerrainTile_Mountain + 0x0D,
        TerrainTile_MountainNotUp       = TerrainTile_Mountain + 0x0E,
        TerrainTile_MountainFull        = TerrainTile_Mountain + 0x0F,

        TerrainTile_Spice               = 0x34,
        TerrainTile_SpiceIsland         = TerrainTile_Spice + 0x00,
        TerrainTile_SpiceUp             = TerrainTile_Spice + 0x01,
        TerrainTile_SpiceRight          = TerrainTile_Spice + 0x02,
        TerrainTile_SpiceUpRight        = TerrainTile_Spice + 0x03,
        TerrainTile_SpiceDown           = TerrainTile_Spice + 0x04,
        TerrainTile_SpiceUpDown         = TerrainTile_Spice + 0x05,
        TerrainTile_SpiceDownRight      = TerrainTile_Spice + 0x06,
        TerrainTile_SpiceNotLeft        = TerrainTile_Spice + 0x07,
        TerrainTile_SpiceLeft           = TerrainTile_Spice + 0x08,
        TerrainTile_SpiceUpLeft         = TerrainTile_Spice + 0x09,
        TerrainTile_SpiceLeftRight      = TerrainTile_Spice + 0x0A,
        TerrainTile_SpiceNotDown        = TerrainTile_Spice + 0x0B,
        TerrainTile_SpiceDownLeft       = TerrainTile_Spice + 0x0C,
        TerrainTile_SpiceNotRight       = TerrainTile_Spice + 0x0D,
        TerrainTile_SpiceNotUp          = TerrainTile_Spice + 0x0E,
        TerrainTile_SpiceFull           = TerrainTile_Spice + 0x0F,

        TerrainTile_ThickSpice          = 0x44,
        TerrainTile_ThickSpiceIsland    = TerrainTile_ThickSpice + 0x00,
        TerrainTile_ThickSpiceUp        = TerrainTile_ThickSpice + 0x01,
        TerrainTile_ThickSpiceRight     = TerrainTile_ThickSpice + 0x02,
        TerrainTile_ThickSpiceUpRight   = TerrainTile_ThickSpice + 0x03,
        TerrainTile_ThickSpiceDown      = TerrainTile_ThickSpice + 0x04,
        TerrainTile_ThickSpiceUpDown    = TerrainTile_ThickSpice + 0x05,
        TerrainTile_ThickSpiceDownRight = TerrainTile_ThickSpice + 0x06,
        TerrainTile_ThickSpiceNotLeft   = TerrainTile_ThickSpice + 0x07,
        TerrainTile_ThickSpiceLeft      = TerrainTile_ThickSpice + 0x08,
        TerrainTile_ThickSpiceUpLeft    = TerrainTile_ThickSpice + 0x09,
        TerrainTile_ThickSpiceLeftRight = TerrainTile_ThickSpice + 0x0A,
        TerrainTile_ThickSpiceNotDown   = TerrainTile_ThickSpice + 0x0B,
        TerrainTile_ThickSpiceDownLeft  = TerrainTile_ThickSpice + 0x0C,
        TerrainTile_ThickSpiceNotRight  = TerrainTile_ThickSpice + 0x0D,
        TerrainTile_ThickSpiceNotUp     = TerrainTile_ThickSpice + 0x0E,
        TerrainTile_ThickSpiceFull      = TerrainTile_ThickSpice + 0x0F,

        TerrainTile_SpiceBloom          = 0x54,
        TerrainTile_SpecialBloom        = 0x55
    } TERRAINTILETYPE;


    /**
        Default constructor. Creates a tile of type Terrain_Sand.
    */
    Tile();
    ~Tile();

    void load(InputStream& stream);
    void save(OutputStream& stream) const;

    void assignAirUnit(Uint32 newObjectID);
    /// Out of line because it enrols this tile in the map's active-corpse
    /// registry, which is what keeps the per-cycle sweep proportional to the
    /// tiles that actually hold a timer instead of the whole map.
    void assignDeadUnit(Uint8 type, Uint8 house, const Coord& position,
                        Uint32 dune2rVisualToken = 0);

    void assignNonInfantryGroundObject(Uint32 newObjectID);
    int assignInfantry(Uint32 newObjectID, Sint8 currentPosition = INVALID_POS);
    void assignUndergroundUnit(Uint32 newObjectID);

    /**
        This method draws the terrain of this tile
        \param xPos the x position of the left top corner of this tile on the screen
        \param yPos the y position of the left top corner of this tile on the screen
    */
    void blitGround(int xPos, int yPos);
    /// Dune2R art over the classic base tile; picks the clip frame the terrain scheduler allows.
    void drawEnhancedGround(int terrainTile, bool observing, int localTeam, const SDL_Rect& drawLocation) const;

    /**
        Single-scan batched ground pass: draws standard terrain directly into the active
        batch and records overlays and occupied tiles into \a lists so Game::drawScreen()
        can flush each texture layer without breaking SDL render batching.
    */
    void collectAndBlitBaseGround(int xPos, int yPos, Uint8 dune2rBlend, bool observing,
                                  int localTeam, bool citySimEnabled, Uint32 gameCycle,
                                  int zoomedTileSize, int drawnTileSize, GroundRenderLists& lists);

    /// Flushes all ground overlay layers collected by collectAndBlitBaseGround().
    static void flushGroundRenderLists(const GroundRenderLists& lists, bool observing,
                                       int localTeam, Uint32 gameCycle,
                                       int zoomedTileSize, int drawnTileSize);

    /**
        This method draws the structures.
        \param xPos the x position of the left top corner of this tile on the screen
        \param yPos the y position of the left top corner of this tile on the screen
    */
    void blitStructures(int xPos, int yPos) const;

    /**
        This method draws the underground units of this tile.
        \param xPos the x position of the left top corner of this tile on the screen
        \param yPos the y position of the left top corner of this tile on the screen
    */
    void blitUndergroundUnits(int xPos, int yPos) const;

    /**
        This method draws the dead units of this tile.
        \param xPos the x position of the left top corner of this tile on the screen
        \param yPos the y position of the left top corner of this tile on the screen
    */
    void blitDeadUnits(int xPos, int yPos);

    /**
        This method draws the infantry units of this tile.
        \param xPos the x position of the left top corner of this tile on the screen
        \param yPos the y position of the left top corner of this tile on the screen
    */
    void blitInfantry(int xPos, int yPos);

    /**
        This method draws the ground units of this tile.
        \param xPos the x position of the left top corner of this tile on the screen
        \param yPos the y position of the left top corner of this tile on the screen
    */
    void blitNonInfantryGroundUnits(int xPos, int yPos);

    /**
        This method draws the air units of this tile.
        \param xPos the x position of the left top corner of this tile on the screen
        \param yPos the y position of the left top corner of this tile on the screen
    */
    void blitAirUnits(int xPos, int yPos);

    /**
        This method draws the infantry units of this tile.
        \param xPos the x position of the left top corner of this tile on the screen
        \param yPos the y position of the left top corner of this tile on the screen
    */
    void blitSelectionRects(int xPos, int yPos) const;


    void update() {
        if (deadUnits.empty())
            return;

        update_impl();
    }

    bool hasDeadUnits() const noexcept { return !deadUnits.empty(); }
    const std::vector<DEADUNITTYPE>& getDeadUnits() const noexcept { return deadUnits; }

    /// Registry bookkeeping for Map's active-corpse list. "Registered" only
    /// promises the tile is in that list; a registered tile may already be
    /// empty again and is dropped by the next sweep.
    bool isDeadUnitRegistered() const noexcept { return deadUnitRegistered; }
    void setDeadUnitRegistered(bool registered) noexcept { deadUnitRegistered = registered; }

    void clearTerrain();

    /// Records sand tracks for one of the eight drawn directions. `direction`
    /// is a plain int so an already-invalid signed angle (a unit's drawnAngle is
    /// a Sint8) arrives as a negative number instead of becoming a large
    /// unsigned value; out-of-range directions are ignored.
    void setTrack(int direction);

    /// Returns true if any track impression on this tile has not yet faded out.
    bool hasActiveTrack(Uint32 gameCycle) const noexcept;

    void selectAllPlayersUnits(int houseID, ObjectBase** lastCheckedObject, ObjectBase** lastSelectedObject);
    void selectAllPlayersUnitsOfType(int houseID, int itemID, ObjectBase** lastCheckedObject, ObjectBase** lastSelectedObject);
    void unassignAirUnit(Uint32 objectID);
    void unassignNonInfantryGroundObject(Uint32 objectID);
    void unassignObject(Uint32 objectID);
    void unassignInfantry(Uint32 objectID, int currentPosition);
    void unassignUndergroundUnit(Uint32 objectID);
    void setType(int newType);
    void squash(UnitBase* crusher = nullptr) const;
    int getInfantryTeam() const;
    FixPoint harvestSpice(FixPoint amount = HARVESTSPEED);
    void setSpice(FixPoint newSpice);

    /**
        Returns the center point of this tile
        \return the center point in world coordinates
    */
    Coord getCenterPoint() const {
        return Coord(location.x*TILESIZE + (TILESIZE / 2), location.y*TILESIZE + (TILESIZE / 2));
    }

    /*!
        returns a pointer to an air unit on this tile (if there's one)
        @return AirUnit* pointer to air unit
    */
    AirUnit* getAirUnit() const;

    /*!
        returns a pointer to a non infantry ground object on this tile (if there's one)
        @return ObjectBase*  pointer to non infantry ground object
    */
    ObjectBase* getNonInfantryGroundObject() const;
    /*!
        returns a pointer to an underground object on this tile (if there's one)
        @return UnitBase*  pointer to underground object(sandworm?)
    */
    UnitBase* getUndergroundUnit() const;

    /*!
        returns a pointer to an ground object on this tile (if there's one)
        @return ObjectBase*  pointer to ground object
    */
    ObjectBase* getGroundObject() const;

    /*!
        returns a pointer to infantry object on this tile (if there's one)
        @return InfantryBase*  pointer to infantry object
    */
    InfantryBase* getInfantry() const;
    ObjectBase* getObject() const;
    ObjectBase* getObjectAt(int x, int y) const;
    ObjectBase* getObjectWithID(Uint32 objectID) const;


    const std::forward_list<Uint32>& getAirUnitList() const {
        return assignedAirUnitList;
    }

    const std::forward_list<Uint32>& getInfantryList() const {
        return assignedInfantryList;
    }

    const std::forward_list<Uint32>& getUndergroundUnitList() const {
        return assignedUndergroundUnitList;
    }

    const std::forward_list<Uint32>& getNonInfantryGroundObjectList() const {
        return assignedNonInfantryGroundObjectList;
    }

    /**
        This method is called when the spice bloom on this till shall be triggered. If this tile has no spice bloom nothing happens.
        \param  pTrigger    the house that triggered the bloom
    */
    void triggerSpiceBloom(House* pTrigger);

    /**
        This method is called when the spice bloom on this tile shall be triggered. If this tile has no spice bloom nothing happens.
        \param  pTrigger    the house that triggered the bloom
    */
    void triggerSpecialBloom(House* pTrigger);

    /**
        Sets this tile as explored for this house.
        \param  houseID the house this tile should be explored for
        \param  cycle   the cycle this happens (normally the current game cycle)
    */
    void setExplored(int houseID, Uint32 cycle) {
        if(houseID >= 0 && houseID < NUM_HOUSES) {
            lastAccess[houseID] = cycle;
            explored[houseID] = true;
        }
    }

    /// Changes the owner; a real change bumps the old and the new owner's ownerRevision().
    void setOwner(int newOwner) noexcept;
    /// Changes whenever any tile's ownership by `houseID` may have changed: a setOwner()
    /// to or from that house, or any tile constructed or loaded. A cache of a pure function
    /// of {tile owner == houseID} is current while this value is unchanged. Never serialised.
    static Uint64 ownerRevision(int houseID) noexcept;
    void setSandRegion(Uint32 newSandRegion) noexcept { sandRegion = newSandRegion; }
    void setDestroyedStructureTile(int newDestroyedStructureTile) noexcept { destroyedStructureTile = newDestroyedStructureTile; };

    bool hasAGroundObject() const noexcept { return (hasInfantry() || hasANonInfantryGroundObject()); }
    bool hasAnAirUnit() const noexcept { return !assignedAirUnitList.empty(); }
    bool hasAnUndergroundUnit() const noexcept { return !assignedUndergroundUnitList.empty(); }
    bool hasANonInfantryGroundObject() const noexcept { return !assignedNonInfantryGroundObjectList.empty(); }
    bool hasAStructure() const;
    bool hasInfantry() const noexcept { return !assignedInfantryList.empty(); }
    bool hasAnObject() const noexcept { return (hasAGroundObject() || hasAnAirUnit() || hasAnUndergroundUnit()); }

    bool hasSpice() const noexcept { return (spice > 0); }
    bool infantryNotFull() const noexcept;
    bool isConcrete() const noexcept { return (type == Terrain_Slab); }
    bool isExploredByHouse(int houseID) const { return houseID >= 0 && houseID < NUM_HOUSES && explored[houseID]; }
    /// The cycle this house last had the tile in sight (0: never, or only at the first cycle).
    Uint32 getLastAccess(int houseID) const { return houseID >= 0 && houseID < NUM_HOUSES ? lastAccess[houseID] : 0; }
    bool isExploredByTeam(int teamID) const;

    bool isFoggedByHouse(int houseID) const noexcept;
    bool isFoggedByTeam(int teamID) const noexcept;
    bool isMountain() const noexcept { return (type == Terrain_Mountain); }
    bool isRock() const noexcept { return ((type == Terrain_Rock) || (type == Terrain_Slab) || (type == Terrain_Mountain)); }

    bool isSand() const noexcept { return (type == Terrain_Sand); }
    bool isDunes() const noexcept { return (type == Terrain_Dunes); }
    bool isSpiceBloom() const noexcept { return ((type == Terrain_SpiceBloom) || (type == Terrain_GreenSpiceBloom) || (type == Terrain_RedSpiceBloom)
                                              || (type == Terrain_PaleLilacSpiceBloom) || (type == Terrain_WhiteSpiceBloom)); }
    bool isSpecialBloom() const noexcept { return (type == Terrain_SpecialBloom); }
    bool isGreenSpice() const noexcept { return ((type == Terrain_GreenSpice) || (type == Terrain_ThickGreenSpice) || (type == Terrain_GreenSpiceBloom)); }
    bool isRedSpice() const noexcept { return ((type == Terrain_RedSpice) || (type == Terrain_ThickRedSpice) || (type == Terrain_RedSpiceBloom)); }
    bool isPaleLilacSpice() const noexcept { return ((type == Terrain_PaleLilacSpice) || (type == Terrain_ThickPaleLilacSpice) || (type == Terrain_PaleLilacSpiceBloom)); }
    bool isWhiteSpice() const noexcept { return ((type == Terrain_WhiteSpice) || (type == Terrain_ThickWhiteSpice) || (type == Terrain_WhiteSpiceBloom)); }
    bool isSpice() const noexcept { return ((type == Terrain_Spice) || (type == Terrain_ThickSpice)
                                         || (type == Terrain_GreenSpice) || (type == Terrain_ThickGreenSpice)
                                         || (type == Terrain_RedSpice) || (type == Terrain_ThickRedSpice)
                                         || (type == Terrain_PaleLilacSpice) || (type == Terrain_ThickPaleLilacSpice)
                                         || (type == Terrain_WhiteSpice) || (type == Terrain_ThickWhiteSpice)); }
    bool isThickSpice() const noexcept { return ((type == Terrain_ThickSpice)
                                              || (type == Terrain_ThickGreenSpice)
                                              || (type == Terrain_ThickRedSpice)
                                              || (type == Terrain_ThickPaleLilacSpice)
                                              || (type == Terrain_ThickWhiteSpice)); }

    Uint32 getSandRegion() const noexcept { return sandRegion; }
    int getOwner() const noexcept { return owner; }
    int getType() const noexcept { return type; }
    FixPoint getSpice() const noexcept { return spice; }

    FixPoint getSpiceRemaining() const noexcept { return spice; }

    const Coord& getLocation() const noexcept { return location; }

    Uint32 getRadarColor(House* pHouse, bool radar);
    Uint32 getFogColor() const noexcept { return fogColor; }
    void setFogColor(Uint32 color) noexcept { fogColor = color; }
    int getTerrainTile() const;
    /// The authored Mega Drive metatile to draw here, or -1 to draw getTerrainTile().
    int getDrawnMegaDriveMetatile() const;
    int getHideTile(int teamID) const;
    int getFogTile(int teamID) const;
    int getDestroyedStructureTile() const noexcept { return  destroyedStructureTile; };
    bool hasLargeCrater() const noexcept {
        return std::any_of(damage.begin(), damage.end(), [](const DAMAGETYPE& mark) {
            return mark.tile >= 2;      // both strips hold two small craters first
        });
    }

    bool isBlocked() const noexcept {
        return (isMountain() || hasAGroundObject());
    }

    // --- DuneCity accessors ---
    DuneCity::ZoneType getCityZoneType() const noexcept { return cityZoneType_; }
    void setCityZoneType(DuneCity::ZoneType z) noexcept { cityZoneType_ = z; }
    uint8_t getCityZoneDensity() const noexcept { return cityZoneDensity_; }
    void setCityZoneDensity(uint8_t d) noexcept { cityZoneDensity_ = d; }
    bool isCityPowered() const noexcept { return cityPowered_; }
    void setCityPowered(bool p) noexcept { cityPowered_ = p; }
    /// True if a player-placed Road structure occupies this tile. Roads are a
    /// build-menu item (like concrete slabs): they mutate tile state rather
    /// than spawning an object, so they aren't selectable and units traverse
    /// them via the underlying terrain. Power in DuneCity flows globally
    /// based on produced-vs-required totals, so this flag is no longer about
    /// electrical conductivity — it strictly tracks "is there a road here".
    bool isRoad() const noexcept { return isRoad_; }
    bool hasPreparedFoundation() const noexcept { return isConcrete() || isRoad(); }
    void setRoad(bool r) noexcept {
        isRoad_ = r;
        if (r) { destroyedStructureTile = DestroyedStructure_None; damage.clear(); deadUnits.clear(); }
    }
    bool isRoadConnection() const;
    /// A Park on this tile, while the match rule Parks Count As Roads is on: a road for the city
    /// simulation's zone access and traffic, never for unit movement.
    bool isParkRoad() const;
    static bool parksCountAsRoads();
    bool hasCityZone() const noexcept { return cityZoneType_ != DuneCity::ZoneType::None; }


    void addDamage(Uint32 damageType, int tile, Coord realPos) {
        if (damage.size() >= DAMAGE_PER_TILE) return;

        DAMAGETYPE newDamage;
        newDamage.tile = tile;
        newDamage.damageType = damageType;
        newDamage.realPos = realPos;

        damage.push_back(newDamage);
    }

    /// The Mega Drive hacks keep one crater per tile, in the middle of it. Every further hit draws it one size larger
    /// (0x16FB0). \return false, and the tile is cleared of other marks, if it has no crater of this kind yet
    bool growCrater(Uint32 damageType) {
        if(damage.empty() || damage.front().damageType != damageType) {
            damage.clear();
            return false;
        }
        damage.erase(damage.begin() + 1, damage.end());
        if(damage.front().tile < 4) damage.front().tile += 2;
        damage.front().realPos = location * TILESIZE + Coord(TILESIZE/2, TILESIZE/2);
        return true;
    }

    void refreshTerrainSprite();

    Coord   location;   ///< location of this tile in map coordinates

private:

    Uint32      type;           ///< the type of the tile (Terrain_Sand, Terrain_Rock, ...)

    Uint32      fogColor;       ///< remember last color (radar)

    Sint32      owner;          ///< house ID of the owner of this tile
    Uint32      sandRegion;     ///< used by sandworms to check if can get to a unit

    FixPoint    spice;          ///< how much spice on this particular tile is left

    zoomable_texture sprite{};  ///< the graphic to draw

    Sint32                          destroyedStructureTile;         ///< the tile drawn for a destroyed structure
    Uint32                          tracksCreationTime[NUM_ANGLES]; ///< Contains the game cycle the tracks on sand appeared
    std::vector<DAMAGETYPE>         damage;                         ///< damage positions
    std::vector<DEADUNITTYPE>       deadUnits;                      ///< dead units

    // Forward links keep the successor valid while squash()/setType() remove
    // the current occupant. Most tiles are empty: no tail, size or reverse links.
    std::forward_list<Uint32> assignedAirUnitList;
    std::forward_list<Uint32> assignedInfantryList;
    std::forward_list<Uint32> assignedUndergroundUnitList;
    std::forward_list<Uint32> assignedNonInfantryGroundObjectList;

    Uint32      lastAccess[NUM_HOUSES];    ///< contains for every team when this tile was seen last by this house
    bool        explored[NUM_HOUSES];      ///< contains for every team if this tile is explored

    // --- DuneCity overlay fields ---
    DuneCity::ZoneType  cityZoneType_ = DuneCity::ZoneType::None;
    uint8_t             cityZoneDensity_ = 0;   ///< population level within zone (0-8)
    uint16_t            cityTileId_ = 0;        ///< Micropolis-style tile character
    bool                cityPowered_ = false;   ///< connected to power grid (legacy; power flows globally now)
    bool                isRoad_ = false;        ///< a player-placed Road structure occupies this tile

    bool                deadUnitRegistered = false; ///< in Map's active-corpse list; derived, never saved

    void update_impl();

    template<typename Pred>
    void selectFilter(int houseID, ObjectBase** lastCheckedObject, ObjectBase** lastSelectedObject, Pred&& predicate);
};



#endif //TILE_H
