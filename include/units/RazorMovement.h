#ifndef RAZORMOVEMENT_H
#define RAZORMOVEMENT_H

#include <DataTypes.h>
#include <fixmath/FixPoint.h>
#include <units/RazorMovementRomData.h>

#include <algorithm>
#include <array>

/**
    How long the Mega Drive hack's ground units take for a tile, in its frames (1/60 s).

    The hack multiplies speed and throttle (landscape, movement class) and moves a unit by 1/8 of a tile, or 1/9 of a
    diagonal one, whenever an accumulator that grows every third frame overflows (ROM 0x1BA30). The unit's script looks
    whether it has arrived every 15 frames, and every unit but the Harvester, the MCV and the Saboteur then waits
    another 5 before the next tile. All numbers were checked against the running game.
*/
namespace RazorMovement {

namespace Data = RazorMovementRomData;

/// The ROM's entry for a ground unit, or nullptr: aircraft, worms and everything the hack does not have.
inline const Data::Unit* unit(int item) {
    static constexpr auto index = [] {
        std::array<signed char, Num_ItemID> table{};
        for(auto& entry : table) entry = -1;
        for(size_t i = 0; i < std::size(Data::kUnits); ++i) table[Data::kUnits[i].item] = static_cast<signed char>(i);
        return table;
    }();
    return item >= 0 && item < Num_ItemID && index[item] >= 0 ? &Data::kUnits[index[item]] : nullptr;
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

/// Frames from the start of one tile to the start of the next; 0 if the item is not one of the ROM's ground units.
inline int tileFrames(int item, TERRAINTYPE terrain, bool diagonal, bool damaged) {
    const Data::Unit* data = unit(item);
    if(data == nullptr) return 0;
    int throttle = Data::kThrottle[landscape(terrain)][data->column];
    // Closed to this class in the hack; the unit is here all the same, so it drives as on sand.
    if(throttle == 0) throttle = Data::kThrottle[Data::Sand][data->column];
    if(damaged) throttle -= throttle/4;
    const int speed = (data->speed*throttle + 0x50) / 256;
    const int increment = speed >= 16 ? 255 : std::max(1, speed*16);
    const int moves = ((diagonal ? 9 : 8)*256 + increment - 1) / increment;
    const bool waits = item != Unit_Harvester && item != Unit_MCV && item != Unit_Saboteur;
    return (3*moves + 14)/15*15 + (waits ? 5 : 0);
}

/// Frames on rock, which MaxSpeed in mods/Razor/ObjectData.ini stands for.
inline int referenceFrames(int item) {
    return tileFrames(item, Terrain_Rock, false, false);
}

/// World units per game cycle of a unit that takes this many frames for a tile.
inline FixPoint speed(int frames) { return 61.44_fix/frames; }

} // namespace RazorMovement

#endif // RAZORMOVEMENT_H
