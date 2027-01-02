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

#ifndef MAP_H
#define MAP_H

#include <Tile.h>
#include <dunecity/CityMapLayer.h>
#include <misc/InputStream.h>
#include <misc/OutputStream.h>
#include <misc/exceptions.h>
#include <misc/Random.h>
#include <players/DeviationReward.h>
#include <players/QuantBotMissionAuthority.h>

#include <cstdio>
#include <utility>

class INIFile;

class Map
{
public:
    /**
        Creates a map of size xSize x ySize. The map is initialized with all tiles of type Terrain_Sand.
    */
    Map(int xSize, int ySize);
    Map(const Map& o) = delete;
    Map(Map&& o) = delete;
    ~Map();

    Map& operator=(const Map &) = delete;
    Map& operator=(Map &&) = delete;

    void load(InputStream& stream);
    void save(OutputStream& stream) const;

    void createSandRegions();

    /// Dead-unit timers are the only per-cycle tile work, and they exist on a
    /// handful of tiles at a time. These three keep a deterministic list of
    /// those tiles so the cycle no longer walks all sizeX*sizeY of them.
    /// The list holds tile indices, not pointers: load() reallocates `tiles`.
    /// It is derived state and is never serialised.
    void registerDeadUnitTile(Tile& tile);
    void updateActiveDeadUnitTiles();
    void rebuildActiveDeadUnitTiles();
    size_t getActiveDeadUnitTileCount() const noexcept { return activeDeadUnitTiles.size(); }

    /// What a shot does to open ground in the Mega Drive hacks (0x16E00): a new crater, or the one there grows.
    void leaveCrater(const Coord& pos);

    /**
        \param  provenance  who to credit for everything this impact removes, snapshotted when
                            the shot was fired. Leave unknown to decide from the live damager.
    */
    void damage(Uint32 damagerID, House* damagerOwner, const Coord& realPos, Uint32 bulletID, FixPoint damage, int damageRadius, bool air, bool affectTerrain = true, Uint32 interceptedAirUnit = NONE_ID,
                const DeviationReward::Provenance& provenance = DeviationReward::Provenance(),
                const QuantBotMissionAuthority::Origin& captureOrigin = QuantBotMissionAuthority::Origin());
    static Coord getMapPos(int angle, const Coord& source);
    /// Removes objectID from every tile list that holds it. Visits only the tiles of
    /// objectTiles instead of all sizeX*sizeY: the same tiles change, in the same order.
    void removeObjectFromMap(Uint32 objectID);

    /// Tiles that may hold an assigned object (air, infantry, underground or other
    /// ground list): a superset of the occupied tiles, one bit per tile index.
    /// Tile calls these after its lists change; objects are only ever assigned to
    /// the tiles of currentGameMap. An assignment to a tile of no current map is
    /// counted, and the next removeObjectFromMap then scans every tile and rebuilds
    /// the set. Derived state, never serialised.
    static void noteObjectAssigned(const Tile& tile);
    static void noteObjectReleased(const Tile& tile);
    void rebuildObjectTiles();
    /// objectTiles when it is complete for this map, else nullptr (an assignment went
    /// untracked, or this is not currentGameMap). A clear bit at tileIndex(x,y) means
    /// getTile(x,y)->hasAnObject() is false; a set bit says nothing.
    const Uint64* objectTileBits() const noexcept;

    /// Tiles that hold spice (Tile::hasSpice()), one bit per tile index. Tile reports
    /// every change of its spice amount; a change on a tile of no current map is counted,
    /// and the next spiceTileBits() then rebuilds the set from the tiles. Derived state,
    /// never serialised.
    static void noteSpiceChanged(const Tile& tile);
    /// The complete spice set, rebuilt first when a change went untracked; nullptr for a
    /// map that is not currentGameMap. A bit is set exactly when that tile hasSpice().
    const Uint64* spiceTileBits();

    size_t tileIndex(int xPos, int yPos) const noexcept {
        return static_cast<size_t>(xPos) * static_cast<size_t>(sizeY) + static_cast<size_t>(yPos);
    }
    static bool tileBit(const Uint64* bits, size_t index) noexcept {
        return ((bits[index >> 6] >> (index & 63)) & 1) != 0;
    }
    void spiceRemoved(const Coord& coord);
    void selectObjects(const House* pHouse, int x1, int y1, int x2, int y2, int realX, int realY, bool objectARGMode);

    void viewMap(int houseID, const Coord& location, const int maxViewRange);
    void viewMap(int houseID, int x, int y, const int maxViewRange) {
        viewMap(houseID, Coord(x, y), maxViewRange);
    }

    bool findSpice(Coord& destination, const Coord& origin) const;
    bool okayToPlaceStructure(int x, int y, int buildingSizeX, int buildingSizeY, bool tilesRequired, const House* pHouse, bool bIgnoreUnits = false) const;
    bool okayToPlaceStructure(int x, int y, int buildingSizeX, int buildingSizeY, bool tilesRequired, const House* pHouse, bool bIgnoreUnits, int itemID) const;
    bool isAStructureGap(int x, int y, int buildingSizeX, int buildingSizeY) const; // Allows AI to check to see if a gap exists between the current structure
    bool isWithinBuildRange(int x, int y, const House* pHouse) const;
    static int getPosAngle(const Coord& source, const Coord& pos);
    Coord findClosestEdgePoint(const Coord& origin, const Coord& buildingSize) const;
    Coord findDeploySpot(UnitBase* pUnit, const Coord& origin, Random& randomGen, const Coord& gatherPoint = Coord::Invalid(), const Coord& buildingSize = Coord(0, 0)) const; //building size is num squares

    std::pair<int, int> chooseGeneratedSpiceTerrain(int thinSpiceTerrain = Terrain_Spice, int thickSpiceTerrain = Terrain_ThickSpice) const;
    void createSpiceField(Coord location, int radius, bool centerIsThickSpice = false, int thinSpiceTerrain = Terrain_Spice, int thickSpiceTerrain = Terrain_ThickSpice) const;

    /// Substrate only; occupied tiles and authored buildings keep their own placement rules.
    bool isBuildableRock(int x, int y) const;

    /// Reads [MEGADRIVE_TILES] of a Mega Drive map: after its terrain is laid out, and again after a save
    /// is loaded. Each tile's authored terrain comes from [MAP], not from the tile, because a loaded game
    /// has harvested spice and laid slabs since; those keep the normal bitmask rendering.
    void loadMegaDriveMetatiles(const INIFile& inifile);

    /// Which sheet the metatile IDs index: 0 is razor/metatiles.png, 1 the Dynasty hack's own tileset.
    int getMegaDriveMetatileSheet() const noexcept { return megaDriveMetatileSheet; }

    /// Raw Mega Drive ROM metatile ID (0..255) for authored maps, used by terrain art and
    /// buildability. Restored from the saved scenario's [MEGADRIVE_TILES], not serialized here.
    void setMegaDriveMetatile(int xPos, int yPos, Uint8 metatileId, int initialTerrain) {
        if (!tileExists(xPos, yPos)) return;
        const size_t total = static_cast<size_t>(sizeX) * static_cast<size_t>(sizeY);
        if (megaDriveMetatiles.size() != total) {
            megaDriveMetatiles.assign(total, -1);
            megaDriveInitialTerrain.assign(total, 0xFF);
        }
        const size_t idx = tileIndex(xPos, yPos);
        megaDriveMetatiles[idx] = static_cast<Sint16>(metatileId);
        megaDriveInitialTerrain[idx] = static_cast<Uint8>(initialTerrain);
    }

    int getMegaDriveMetatile(int xPos, int yPos, int currentTerrain) const noexcept {
        if (megaDriveMetatiles.empty() || !tileExists(xPos, yPos)) return -1;
        const size_t idx = tileIndex(xPos, yPos);
        const Sint16 id = megaDriveMetatiles[idx];
        if (id < 0 || megaDriveInitialTerrain[idx] != static_cast<Uint8>(currentTerrain)) return -1;
        return static_cast<int>(id);
    }

    /// The terrain an authored Mega Drive map gave this tile, or -1 without one.
    int getMegaDriveInitialTerrain(int xPos, int yPos) const noexcept {
        if (megaDriveMetatiles.empty() || !tileExists(xPos, yPos)) return -1;
        const size_t idx = tileIndex(xPos, yPos);
        return megaDriveMetatiles[idx] < 0 ? -1 : megaDriveInitialTerrain[idx];
    }

    Uint32 getPathingRevision() const noexcept {
        return pathingRevision;
    }

    void incrementPathingRevision() noexcept;
    // Terrain-only connectivity is shared by all vehicles. Moving occupants do
    // not invalidate it; detailed routes still use the ordinary pathfinder.
    void invalidateTerrainConnectivity() noexcept { vehicleTerrainRegions.clear(); }
    bool terrainAttackReachable(const ObjectBase& seeker, const ObjectBase& target) const;
    /// The terrain-connected vehicle region of a tile (0 = a mountain or off the map): two tiles
    /// with the same nonzero region are connected for vehicles, ignoring occupants.
    int vehicleTerrainRegion(const Coord& at) const;
    /// The region a vehicle at this place can drive in; one that starts the map on a mountain (Full Version) drives off it.
    int vehicleStartRegion(const Coord& at) const;
    void restoreObserverPathingRevision(Uint32 revision) noexcept { pathingRevision=revision; }

    Sint32 getSizeX() const noexcept {
        return sizeX;
    }

    Sint32 getSizeY() const noexcept {
        return sizeY;
    }

    bool tileExists(int xPos, int yPos) const noexcept {
        return ((xPos >= 0) && (xPos < sizeX) && (yPos >= 0) && (yPos < sizeY));
    }

    bool tileExists(const Coord& pos) const noexcept {
        return tileExists(pos.x, pos.y);
    }

    const Tile* getTile(int xPos, int yPos) const {
        const auto tile = getTile_internal(xPos, yPos);

        if (!tile)
            THROW(std::out_of_range, "Tile (%d, %d) does not exist!", xPos, yPos);

        return tile;
    }

    Tile* getTile(int xPos, int yPos) {
        const auto tile = getTile_internal(xPos, yPos);

        if (!tile)
            THROW(std::out_of_range, "Tile (%d, %d) does not exist!", xPos, yPos);

        return tile;
    }

    const Tile* getTile(const Coord& location) const {
        return getTile(location.x, location.y);
    }

    Tile* getTile(const Coord& location) {
        return getTile(location.x, location.y);
    }

    template<typename F>
    void for_all(F&& f)
    {
        std::for_each(std::begin(tiles), std::end(tiles), f);
    }

    template<typename F>
    void for_all(F&& f) const
    {
        std::for_each(std::begin(tiles), std::end(tiles), f);
    }

    template<typename F>
    void for_each(int x1, int y1, int x2, int y2, F&& f) const
    {
        if (x1 < 0)
            x1 = 0;
        if (x2 < x1)
            x2 = x1;
        else if (x2 >= sizeX)
            x2 = sizeX;
        if (x1 > x2)
            x1 = x2;

        if (y1 < 0)
            y1 = 0;
        if (y2 < y1)
            y2 = y1;
        else if (y2 >= sizeY)
            y2 = sizeY;
        if (y1 > y2)
            y1 = y2;

        for (auto x = x1; x < x2; ++x) {
            for (auto y = y1; y < y2; ++y) {
                f(tiles[tile_index(x, y)]);
            }
        }
    }

    template<typename F>
    void for_each(int x1, int y1, int x2, int y2, F&& f)
    {
        if (x1 < 0)
            x1 = 0;
        if (x2 < x1)
            x2 = x1;
        else if (x2 >= sizeX)
            x2 = sizeX;
        if (x1 > x2)
            x1 = x2;

        if (y1 < 0)
            y1 = 0;
        if (y2 < y1)
            y2 = y1;
        else if (y2 >= sizeY)
            y2 = sizeY;
        if (y1 > y2)
            y1 = y2;

        for (auto x = x1; x < x2; ++x) {
            for (auto y = y1; y < y2; ++y) {
                f(tiles[tile_index(x, y)]);
            }
        }
    }

private:
    Sint32  sizeX;                          ///< number of tiles this map is wide (read only)
    Sint32  sizeY;                          ///< number of tiles this map is high (read only)
    std::vector<Tile> tiles;                ///< the 2d-array containing all the tiles of the map
    ObjectBase* lastSinglySelectedObject;   ///< The last selected object. If selected again all units of the same type are selected
    Uint32 pathingRevision = 0;             ///< Bumps when long-lived blocking geometry changes to invalidate cached paths
    mutable std::vector<int> vehicleTerrainRegions; // Derived; never serialized.
    mutable unsigned terrainConnectivityBuilds = 0;
    std::vector<Uint32> activeDeadUnitTiles;        // Tile indices with running dead-unit timers. Derived; never serialized.
    std::vector<Uint64> objectTiles;                // Bit per tile index; see noteObjectAssigned(). Derived; never serialized.
    Uint64 objectTilesUntrackedMark = 0;            // untracked assignments counted when objectTiles was last complete
    std::vector<Uint64> spiceTiles;                 // Bit per tile index; see noteSpiceChanged(). Derived; never serialized.
    Uint64 spiceTilesUntrackedMark = 0;             // untracked spice changes counted when spiceTiles was last complete
    std::vector<Sint16> megaDriveMetatiles;         // Optional raw Mega Drive ROM metatile (0..255) per tile. Presentation-only.
    int megaDriveMetatileSheet = 0;                 // Presentation-only.
    std::vector<Uint8> megaDriveInitialTerrain;     // Initial terrain type for megaDriveMetatiles validity. Presentation-only.
    void rebuildSpiceTiles();
    size_t tileIndexOf(const Tile& tile) const noexcept;
    void ensureTerrainConnectivity() const;

    void init_tile_location();

    int tile_index(int xPos, int yPos) const noexcept
    {
        return xPos * sizeY + yPos;
    }

    Tile* getTile_internal(int xPos, int yPos) noexcept {
        if (!tileExists(xPos, yPos))
            return nullptr;

        return &tiles[tile_index(xPos, yPos)];
    }

    const Tile* getTile_internal(int xPos, int yPos) const noexcept {
        if (!tileExists(xPos, yPos))
            return nullptr;

        return &tiles[tile_index(xPos, yPos)];
    }
};


#endif // MAP_H
