#ifndef DUNECITY_REFINERY_PLACEMENT_H
#define DUNECITY_REFINERY_PLACEMENT_H

#include <data.h>
#include <dunecity/CityConstants.h>
#include <structures/StructureBase.h>
#include <type_traits>

namespace RefineryPlacement {
// Default-null view preserves the native/human rules without observation work.
struct NativeOccupancy {
    template<class Tile> bool planningHasStructure(const Tile* tile) const { return tile->hasAStructure(); }
    template<class Tile> bool planningHasGroundObject(const Tile* tile) const { return tile->hasAGroundObject(); }
    template<class Tile> bool planningHasCityZone(const Tile* tile) const { return tile->hasCityZone(); }
    template<class Tile> bool planningRefineryAt(const Tile* tile, Coord& at, Coord& size) const {
        const auto* object = tile->getNonInfantryGroundObject();
        if (!object || !object->isAStructure()) return false;
        const int item = object->getItemID();
        if (item != Structure_Refinery && item != Structure_Doublefinery && item != Structure_Worfinery) return false;
        const auto* ref = static_cast<const StructureBase*>(object);
        at = ref->getLocation(); size = ref->getStructureSize();
        return true;
    }
};
// A planner's view of the same ground: units are transient traffic, so only buildings occupy a tile.
struct StandingOccupancy : NativeOccupancy {
    template<class Tile> bool planningHasGroundObject(const Tile* tile) const { return tile->hasAStructure(); }
};
inline bool refinery(int item) {
    return item == Structure_Refinery || item == Structure_Doublefinery || item == Structure_Worfinery;
}

// The Mega Drive packs' rock edge, half sand and closed to buildings, belongs to the desert behind it:
// the edge is up to two tiles deep and no buildable tile there has open sand beside it.
template<class Map>
bool rockEdgeAtSand(const Map& map, int x, int y) {
    if (!map.getTile(x, y)->isRock() || map.getTile(x, y)->isMountain() || map.isBuildableRock(x, y)) return false;
    for (int ny = y - 2; ny <= y + 2; ++ny) for (int nx = x - 2; nx <= x + 2; ++nx) {
        if (!map.tileExists(nx, ny)) continue;
        const auto* tile = map.getTile(nx, ny);
        if (tile->isSand() || tile->isDunes() || tile->hasSpice()) return true;
    }
    return false;
}

// N/S/W/E. A corner is not a side, a road is not sand, and an occupied sand tile
// is not a harvester's way into the desert. Units are transient traffic, not buildings.
template<class Map, class Occupancy = NativeOccupancy>
unsigned sandSides(const Map& map, int x, int y, int w, int h, const Occupancy* occupancy = nullptr) {
    auto harvestable = [&](int tx, int ty) {
        if (!map.tileExists(tx, ty)) return false;
        const auto* tile = map.getTile(tx, ty);
        return !(occupancy ? occupancy->planningHasStructure(tile) : tile->hasAStructure())
            && !(occupancy ? occupancy->planningHasCityZone(tile) : tile->hasCityZone()) && !tile->isRoad()
            && (tile->isSand() || tile->isDunes() || tile->hasSpice() || rockEdgeAtSand(map, tx, ty));
    };
    unsigned sides = 0;
    for (int dx = 0; dx < w; ++dx) {
        if (harvestable(x + dx, y - 1)) sides |= 1;
        if (harvestable(x + dx, y + h)) sides |= 2;
    }
    for (int dy = 0; dy < h; ++dy) {
        if (harvestable(x - 1, y + dy)) sides |= 4;
        if (harvestable(x + w, y + dy)) sides |= 8;
    }
    return sides;
}

// Ring offsets, including their corners. The sand-facing side never gets auto-paved;
// the other sides keep city frontage and the existing road network's connections.
inline bool onSandSide(unsigned sides, int dx, int dy, int w, int h) {
    return ((sides & 1) && dy == -1) || ((sides & 2) && dy == h)
        || ((sides & 4) && dx == -1) || ((sides & 8) && dx == w);
}

// Do not use an old road ring as the desert frontage, nor erase a neighbour's
// roads to manufacture it. Choose an already road-free sand edge instead.
template<class Map, class Occupancy = NativeOccupancy>
unsigned roadFreeSandSides(const Map& map, int x, int y, int w, int h, const Occupancy* occupancy = nullptr) {
    const unsigned sides = sandSides(map, x, y, w, h, occupancy);
    if (!sides) return 0;
    for (int dy = -1; dy <= h; ++dy) for (int dx = -1; dx <= w; ++dx) {
        if (!onSandSide(sides, dx, dy, w, h) || !map.tileExists(x + dx, y + dy)) continue;
        if (map.getTile(x + dx, y + dy)->isRoad()) return 0;
    }
    return sides;
}

inline bool overlapsSandSide(unsigned sides, int rx, int ry, int rw, int rh,
                             int x, int y, int w, int h) {
    auto overlaps = [&](int sx, int sy, int sw, int sh) {
        return x < sx + sw && sx < x + w && y < sy + sh && sy < y + h;
    };
    return ((sides & 1) && overlaps(rx - 1, ry - 1, rw + 2, 1))
        || ((sides & 2) && overlaps(rx - 1, ry + rh, rw + 2, 1))
        || ((sides & 4) && overlaps(rx - 1, ry - 1, 1, rh + 2))
        || ((sides & 8) && overlaps(rx + rw, ry - 1, 1, rh + 2));
}

// Constant-size point query for explicit road repair/placement, not only auto-paving.
template<class Map, class Occupancy = NativeOccupancy>
bool sandFrontageAt(const Map& map, int x, int y, const Occupancy* occupancy = nullptr) {
    for (int ny = y - 1; ny <= y + 1; ++ny) for (int nx = x - 1; nx <= x + 1; ++nx) {
        if (!map.tileExists(nx, ny)) continue;
        Coord at, size;
        if (occupancy) {
            if (!occupancy->planningRefineryAt(map.getTile(nx, ny), at, size)) continue;
        } else {
            const auto* object = map.getTile(nx, ny)->getNonInfantryGroundObject();
            if (!object || !object->isAStructure() || !refinery(object->getItemID())) continue;
            const auto* ref = static_cast<const StructureBase*>(object);
            at = ref->getLocation(); size = ref->getStructureSize();
        }
        const unsigned sides = sandSides(map, at.x, at.y, size.x, size.y, occupancy);
        if (overlapsSandSide(sides, at.x, at.y, size.x, size.y, x, y, 1, 1)) return true;
    }
    return false;
}

// The city side must really be paveable, not another refinery's protected
// harvester frontage. Callers may also exclude reserved/soon-covered tiles.
template<class Map, class Available, class Occupancy = NativeOccupancy,
         std::enable_if_t<std::is_invocable_r_v<bool, Available, int, int>, int> = 0>
bool cityFrontage(const Map& map, int x, int y, int w, int h, unsigned sides, Available available,
                  const Occupancy* occupancy = nullptr) {
    for (int dy = -1; dy <= h; ++dy) for (int dx = -1; dx <= w; ++dx) {
        if (dx >= 0 && dx < w && dy >= 0 && dy < h) continue;
        if (onSandSide(sides, dx, dy, w, h)) continue;
        const int tx = x + dx, ty = y + dy;
        if (!map.tileExists(tx, ty) || !available(tx, ty)) continue;
        const auto* tile = map.getTile(tx, ty);
        if (tile->isRoad()) return true;
        if (!(occupancy ? occupancy->planningHasGroundObject(tile) : tile->hasAGroundObject())
            && !(occupancy ? occupancy->planningHasCityZone(tile) : tile->hasCityZone())
            && DuneCity::isCityBuildableTerrain(tile->getType()) && !sandFrontageAt(map, tx, ty, occupancy)) return true;
    }
    return false;
}

template<class Map, class Occupancy = NativeOccupancy>
bool cityFrontage(const Map& map, int x, int y, int w, int h, unsigned sides, const Occupancy* occupancy = nullptr) {
    return cityFrontage(map, x, y, w, h, sides, [](int, int) { return true; }, occupancy);
}
} // namespace RefineryPlacement
#endif
