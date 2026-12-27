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
    static constexpr int kAtlasCols = 6;
    static constexpr int kAtlasRows = 4;
    static constexpr int kAtlasGutter = 2;

    bool ensureTextures(SDL_Renderer* renderer);
    SDL_Rect slotRect(int slotIndex) const noexcept;

    SDL_Renderer* cachedRenderer_ = nullptr;
    // Single packed atlas holding all 8 sand + 8 rock + 4 spice + 3 cliff-shadow
    // tiles so drawGroundDetailPass executes in one batched GPU draw call.
    sdl2::texture_ptr atlasTex_;
    int detailPixels_ = kTilePixels * 3;
};

#endif // HIGHRESTERRAIN_H
