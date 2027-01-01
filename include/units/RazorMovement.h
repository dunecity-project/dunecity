#ifndef RAZORMOVEMENT_H
#define RAZORMOVEMENT_H

#include <DataTypes.h>
#include <data.h>
#include <fixmath/FixPoint.h>
#include <mod/ModManager.h>
#include <units/FullVersionMovementRomData.h>
#include <units/RazorMovementRomData.h>
#include <units/SegaOriginalMovementRomData.h>
#include <units/TournamentRomData.h>

#include <algorithm>
#include <array>

/**
    How long the Mega Drive hacks' ground units take for a tile, in its frames (1/60 s).

    The hack multiplies speed and throttle (landscape, movement class) and moves a unit by 1/8 of a tile, or 1/9 of a
    diagonal one, whenever an accumulator that grows every third frame overflows (ROM 0x1BA30). The unit's script looks
    whether it has arrived every 15 frames, and every unit but the Harvester, the MCV and the Saboteur then waits
    another 5 before the next tile. All numbers were checked against the running game.
*/
namespace RazorMovement {

namespace Data = RazorMovementRomData;

using UnitTable = std::array<const Data::Unit*, Num_ItemID>;

template<size_t N>
constexpr UnitTable unitTable(const Data::Unit (&units)[N]) {
    UnitTable table{};
    for(const auto& unit : units) table[unit.item] = &unit;
    return table;
}

/// The running hack's entry for a ground unit, or nullptr: aircraft, worms and everything the hack does not have.
inline const Data::Unit* unit(int item) {
    static constexpr UnitTable kTables[kNumMegaDriveHacks] = {
        unitTable(Data::kUnits), unitTable(FullVersionMovementRomData::kUnits),
        unitTable(Tournament::kUnits), unitTable(SegaOriginal::kUnits)};
    const int hack = std::max(0, static_cast<int>(ModManager::instance().getMegaDriveHack()));
    return item >= 0 && item < Num_ItemID ? kTables[hack][item] : nullptr;
}

/// Only Razor's three small wheeled vehicles leave the sand undisturbed.
inline bool leavesTracks(int item) {
    return (item != Unit_Trike && item != Unit_Quad && item != Unit_RocketTrike)
        || !ModManager::instance().isRazorContentActive();
}

/// The running hack's throttle of 256 for a landscape and column; 0 is impassable.
inline int throttleOf(Data::Landscape landscape, int column) {
    switch(ModManager::instance().getMegaDriveHack()) {
        case MegaDriveHack::FullVersion:        return FullVersionMovementRomData::kThrottle[landscape][column];
        case MegaDriveHack::TournamentEdition:  return Tournament::kThrottle[landscape][column];
        case MegaDriveHack::Original:           return SegaOriginal::kThrottle[landscape][column];
        default:                                return Data::kThrottle[landscape][column];
    }
}

inline Data::Landscape landscape(TERRAINTYPE terrain) {
    switch(terrain) {
        case Terrain_Slab:          return Data::Slab;
        case Terrain_Rock:          return Data::Rock;
        case Terrain_Mountain:      return Data::Mountain;
        case Terrain_Dunes:         return Data::Dunes;
        case Terrain_Sand:          return Data::Sand;
        case Terrain_SpiceBloom:
        case Terrain_SpecialBloom:  return Data::Bloom;
        default:                    return Data::Spice;
    }
}

/// Path admission uses the same throttle as movement, including each hack's closed bloom classes.
inline bool canEnter(int item, TERRAINTYPE terrain) {
    if(!ModManager::instance().isMegaDriveContentActive()) return true;
    const Data::Unit* data = unit(item);
    return data == nullptr || throttleOf(landscape(terrain), data->column) != 0;
}

/// A worm's ground step is fixed (ROM 0x1C19A): it crosses any tile in this many frames (measured in the running game).
constexpr int kSandwormTileFrames = 35;

/// Does this ground unit move at the hack's pace?
inline bool timed(int item) { return isSandwormUnit(item) || unit(item) != nullptr; }

/// Frames from the start of one tile to the start of the next; 0 if the item is not one of the ROM's ground units.
inline int tileFrames(int item, TERRAINTYPE terrain, bool diagonal, bool damaged) {
    if(isSandwormUnit(item)) return kSandwormTileFrames;
    const Data::Unit* data = unit(item);
    if(data == nullptr) return 0;
    int throttle = throttleOf(landscape(terrain), data->column);
    // Closed to this class in the hack; the unit is here all the same, so it drives as on sand.
    if(throttle == 0) throttle = throttleOf(Data::Sand, data->column);
    if(damaged) throttle -= throttle/4;
    const int speed = (data->speed*throttle + 0x50) / 256;
    const int increment = speed >= 16 ? 255 : std::max(1, speed*16);
    const int moves = ((diagonal ? 9 : 8)*256 + increment - 1) / increment;
    const bool waits = item != Unit_Harvester && item != Unit_MCV && item != Unit_Saboteur;
    return (3*moves + 14)/15*15 + (waits ? 5 : 0);
}

/// Frames on rock, which MaxSpeed in mods/<hack>/ObjectData.ini stands for.
inline int referenceFrames(int item) {
    return tileFrames(item, Terrain_Rock, false, false);
}

/// World units per game cycle of a unit that takes this many frames for a tile.
inline FixPoint speed(int frames) { return 61.44_fix/frames; }

} // namespace RazorMovement

#endif // RAZORMOVEMENT_H
