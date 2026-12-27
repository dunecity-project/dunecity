/*
 *  This file is part of Dune Legacy / DuneCity.
 *
 *  Presentation-only progressive visual building damage decals for High Res mode.
 *  Strictly lockstep-safe: never mutates simulation state or game RNG.
 */

#ifndef HIGHRESBUILDINGDAMAGE_H
#define HIGHRESBUILDINGDAMAGE_H

#include <SDL.h>

namespace HighResBuildingDamage {

/// Draws progressive scorch marks, armor cracks, roof breaches, and glowing
/// internal fire fissures over a damaged structure in High Res mode.
/// Purely visual; deterministic per objectID.
void drawDamageOverlay(SDL_Renderer* renderer,
                       const SDL_Rect& dest,
                       Uint32 objectID,
                       int tilesX,
                       int tilesY,
                       float healthRatio,
                       Uint32 gameCycleCount);

/// Releases cached procedural decal atlas (safe on renderer reset).
void reset();
void resetGarrisonTextures();

} // namespace HighResBuildingDamage

#endif // HIGHRESBUILDINGDAMAGE_H
