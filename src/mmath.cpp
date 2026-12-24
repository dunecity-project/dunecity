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

#include <mmath.h>

#include <algorithm>
#include <random>
#include <limits>

extern int currentZoomlevel;

// MULTIPLAYER WARNING: This RNG is NON-DETERMINISTIC! ⚠️
// 
// ✅ SAFE to use in:
//    - UI code (menus, animations)
//    - Sound/music selection (cosmetic only)
//    - Network lobby (before game starts)
//    - Map editor
// 
// ❌ NEVER use in gameplay code:
//    - Unit/structure AI decisions
//    - Combat calculations
//    - Pathfinding
//    - Build timers
//    - Any logic that affects game state
// 
// For gameplay: Use currentGame->randomGen (deterministic, synchronized)
// For constructors: Use deterministic formulas (houseID, objectID, etc.)
//
int getRandomInt() {
    static std::random_device randdev;
    static std::minstd_rand randgen(randdev());
    
    return randgen() - randgen.min();
}

int world2zoomedWorld(float x) {
    switch(currentZoomlevel) {
        case 0:     return lround(x*0.25f);
        case 1:     return lround(x*0.5f);
        case 2:     return lround(x*0.75f);
        case 3:
        default:    return lround(x);
    }
}
