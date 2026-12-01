#ifndef DUNECITY_REFINERY_PLACEMENT_H
#define DUNECITY_REFINERY_PLACEMENT_H

#include <data.h>
#include <dunecity/CityConstants.h>
#include <structures/StructureBase.h>

namespace RefineryPlacement {
inline bool refinery(int item) {
    return item == Structure_Refinery || item == Structure_Doublefinery || item == Structure_Worfinery;
}

// N/S/W/E. A corner is not a side, a road is not sand, and an occupied sand tile
// is not a harvester's way into the desert. Units are transient traffic, not buildings.
template<class Map>
unsigned sandSides(const Map& map, int x, int y, int w, int h) {
    auto harvestable = [&](int tx, int ty) {
        if (!map.tileExists(tx, ty)) return false;
        const auto* tile = map.getTile(tx, ty);
        return !tile->hasAStructure() && !tile->hasCityZone() && !tile->isRoad()
            && (tile->isSand() || tile->isDunes() || tile->hasSpice());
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
template<class Map>
unsigned roadFreeSandSides(const Map& map, int x, int y, int w, int h) {
    const unsigned sides = sandSides(map, x, y, w, h);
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
template<class Map>
bool sandFrontageAt(const Map& map, int x, int y) {
    for (int ny = y - 1; ny <= y + 1; ++ny) for (int nx = x - 1; nx <= x + 1; ++nx) {
        if (!map.tileExists(nx, ny)) continue;
        const auto* object = map.getTile(nx, ny)->getNonInfantryGroundObject();
        if (!object || !object->isAStructure() || !refinery(object->getItemID())) continue;
        const auto* ref = static_cast<const StructureBase*>(object);
        const Coord at = ref->getLocation(), size = ref->getStructureSize();
        const unsigned sides = sandSides(map, at.x, at.y, size.x, size.y);
        if (overlapsSandSide(sides, at.x, at.y, size.x, size.y, x, y, 1, 1)) return true;
    }
    return false;
}

// The city side must really be paveable, not another refinery's protected
// harvester frontage. Callers may also exclude reserved/soon-covered tiles.
template<class Map, class Available>
bool cityFrontage(const Map& map, int x, int y, int w, int h, unsigned sides, Available available) {
    for (int dy = -1; dy <= h; ++dy) for (int dx = -1; dx <= w; ++dx) {
        if (dx >= 0 && dx < w && dy >= 0 && dy < h) continue;
        if (onSandSide(sides, dx, dy, w, h)) continue;
        const int tx = x + dx, ty = y + dy;
        if (!map.tileExists(tx, ty) || !available(tx, ty)) continue;
        const auto* tile = map.getTile(tx, ty);
        if (tile->isRoad()) return true;
        if (!tile->hasAGroundObject() && !tile->hasCityZone()
            && DuneCity::isCityBuildableTerrain(tile->getType()) && !sandFrontageAt(map, tx, ty)) return true;
    }
    return false;
}

template<class Map>
bool cityFrontage(const Map& map, int x, int y, int w, int h, unsigned sides) {
    return cityFrontage(map, x, y, w, h, sides, [](int, int) { return true; });
}
} // namespace RefineryPlacement
#endif
