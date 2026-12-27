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

#ifndef HIGHRESTERRAIN_H
#define HIGHRESTERRAIN_H

#include <SDL.h>
#include <misc/SDL2pp.h>

#include <array>

class Map;
class ScreenBorder;

/**
 * Presentation-only ground micro-detail and plateau cliff-shadow renderer
 * for High Res graphics mode.
 *
 * Strictly lockstep-safe: uses a deterministic spatial hash of tile coordinates
 * and reads only live map/tile state without mutating any simulation data or RNG.
 */
class HighResTerrain {
public:
    HighResTerrain() = default;
    ~HighResTerrain() = default;

    HighResTerrain(const HighResTerrain&) = delete;
    HighResTerrain& operator=(const HighResTerrain&) = delete;

    /// Releases cached procedural detail textures (call on renderer shutdown/reinit).
    void reset();

    /// Draws subtle deterministic per-tile anti-repetition micro-detail & cliff drop-shadows
    /// over visible ground tiles [x1..x2) x [y1..y2). Purely visual!
    void drawGroundDetailPass(SDL_Renderer* renderer,
                              const Map* map,
                              const ScreenBorder* screenborder,
                              int x1, int y1, int x2, int y2,
                              int drawnTileSize,
                              bool observing,
                              int localTeam);

private:
    static constexpr int kTilePixels = 48;
    static constexpr int kNumSandVariants = 8;
    static constexpr int kNumRockVariants = 8;
    static constexpr int kNumSpiceVariants = 4;

    bool ensureTextures(SDL_Renderer* renderer);

    SDL_Renderer* cachedRenderer_ = nullptr;
    std::array<sdl2::texture_ptr, kNumSandVariants> sandOverlays_{};
    std::array<sdl2::texture_ptr, kNumRockVariants> rockOverlays_{};
    std::array<sdl2::texture_ptr, kNumSpiceVariants> spiceOverlays_{};
    sdl2::texture_ptr cliffShadowSouth_;
    sdl2::texture_ptr cliffShadowEast_;
    sdl2::texture_ptr cliffShadowSouthEastCorner_;
};

#endif // HIGHRESTERRAIN_H
