/*
 *  This file is part of Dune Legacy / DuneCity.
 *
 *  Presentation-only 3x HD upscaler for Sega Mega Drive sprites in Sega High Res
 *  mode (32 px/tile -> 96 px/tile = 6x Classic linear resolution).
 *
 *  Combines a per-cell alpha-aware xBRZ edge-directed pass (45 deg, 2:1, and 1:2
 *  slopes) with an opaque-masked NW Arrakis bevel, crisp metallic contrast, and
 *  fine deterministic micro-grain so Sega sprites look genuinely higher resolution
 *  while preserving every mod/hack's exact silhouettes, CRAM ramps, and frame layouts.
 */

#ifndef DUNECITY_SEGA_HIGHRES_UPSCALER_H
#define DUNECITY_SEGA_HIGHRES_UPSCALER_H

#include <misc/SDL2pp.h>
#include <SDL.h>

namespace SegaHighResUpscaler {

/// 3x linear upscale over native 32 px/tile Sega Mega Drive art -> 96 px/tile.
inline constexpr int kScaleFactor = 3;

/// Upscales a 32-bit RGBA Sega sprite sheet by 3x strictly within each (cols x rows)
/// animation cell so adjacent frames never bleed across cell boundaries.
/// Set applySurfaceDetail=false for shadows and tiny glowing lamp badges.
sdl2::surface_ptr upscaleSheet3x(SDL_Surface* srcRGBA,
                                 int cols,
                                 int rows,
                                 bool applySurfaceDetail = true,
                                 Uint32 grainSeed = 17u);

} // namespace SegaHighResUpscaler

#endif // DUNECITY_SEGA_HIGHRES_UPSCALER_H
