#ifndef WEAPONRANGEOVERLAY_H
#define WEAPONRANGEOVERLAY_H

#include <Definitions.h>
#include <SDL.h>

#include <set>

class ObjectBase;

/**
    Rings that show how far the selected towers and units can shoot. Drawing only: nothing here
    reaches the simulation. The rings have the shape of the game's own distance measure, which
    counts a diagonal as shorter than a circle would, so what is inside is really in range.
    A group shares one outline. A dashed ring is the longer reach against ornithopters.
*/
namespace WeaponRangeOverlay {

/// Whether the object has a reach to show: it is armed and does not fight at touching distance.
bool shows(const ObjectBase& object);

void draw(const std::set<Uint32>& selection);

}

#endif
