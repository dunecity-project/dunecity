/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 */

#ifndef DUNECITY_ZONEGARRISONPOLICY_H
#define DUNECITY_ZONEGARRISONPOLICY_H

#include <fixmath/FixPoint.h>

#include <cstdint>

/// Zone Garrisons (match rule, default on; Stefan, 2026-11-27: "i want infantry and troopers to be
/// able to occupy friendly and enemy R/I/C - using the capture command ... it now is owned by the
/// house that occupies it"). Pure rules shared by ZoneStructure, InfantryBase, UnitBase and QuantBot;
/// docs/zone-garrisons.md describes the whole feature.
namespace DuneCity::ZoneGarrison {

/// Physical/save storage remains five for older garrisons. Stefan: "change the garrison size
/// max to be in line with density - 3 for density 3 and down to 0".
inline constexpr int kMaxCapacity = 5;

inline constexpr int capacityForDensity(int density) {
    switch(density) {
        case 1: return 1;
        case 2: return 2;
        case 3: return 3;
        default: return 0;
    }
}

/// A capture-ordered soldier enters from any tile touching the zone (diagonals included:
/// blockDistance of a diagonal neighbour is 1.41), so it never has to stand on the building.
inline const FixPoint kEntryDistance = 1.5_fix;

/// Game cycles between target searches of a garrison whose last search found nothing.
inline constexpr int kIdleSearchCycles = 8;

/// Below 30% health, occupants attempt one move to a reachable friendly shelter.
/// Without room elsewhere they stay inside until recovery and a later crossing.
inline constexpr int kEvacuateHealthPercent = 30;

/// Is a zone at HEALTH of MAXHEALTH too damaged to hold, at threshold PERCENT?
inline constexpr bool belowEvacuateHealth(int health, int maxHealth, int percent) {
    return percent > 0 && int64_t(health) * 100 < int64_t(maxHealth) * percent;
}

/// Garrison admission for a soldier of house OWN (team OWNTEAM) against a zone
/// held by house ZONEOWNER (team ZONETEAM) with OCCUPANTS soldiers of house GARRISONHOUSE inside.
enum class Entry {
    Enter,          ///< walk in: an own zone with room, or an enemy zone nobody holds
    EnterAndTake,   ///< walk in and the zone becomes the soldier's house's (enemy, empty)
    Refused,        ///< full, held by another house, or an ally's zone
};

inline constexpr Entry entryFor(int ownHouse, int ownTeam, int zoneOwner, int zoneTeam,
                                int occupants, int garrisonHouse, int capacity) {
    if(occupants >= capacity) return Entry::Refused;
    if(occupants > 0 && garrisonHouse != ownHouse) return Entry::Refused;
    if(zoneTeam != ownTeam) {
        if(occupants > 0) return Entry::Refused;
        return Entry::EnterAndTake;
    }
    if(zoneOwner != ownHouse) return Entry::Refused;
    return Entry::Enter;
}

} // namespace DuneCity::ZoneGarrison

#endif // DUNECITY_ZONEGARRISONPOLICY_H
