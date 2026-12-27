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

#ifndef HIGHRESLIGHTING_H
#define HIGHRESLIGHTING_H

#include <DataTypes.h>
#include <misc/RobustList.h>
#include <misc/SDL2pp.h>

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class ScreenBorder;
class Map;
class Tile;
class Bullet;
class Explosion;

/**
 * Presentation-only lighting and cast-shadow renderer for High Res graphics mode.
 *
 * Strictly lockstep-safe: reads only live render state, never mutates any game
 * object, tile, map, house, bullet, explosion, or simulation RNG.
 */
class HighResLighting {
public:
    HighResLighting() = default;
    ~HighResLighting() = default;

    HighResLighting(const HighResLighting&) = delete;
    HighResLighting& operator=(const HighResLighting&) = delete;

    /// Releases transient frame/target state (safe on new game or style switch).
    void reset();

    /// 1. Directional cast shadows for buildings (call BEFORE drawing structures).
    void drawStructureShadows(SDL_Renderer* renderer,
                              const ScreenBorder* screenborder,
                              const std::vector<Tile*>& structureTiles,
                              bool observing,
                              int localTeam,
                              bool debug);

    /// 2. Soft grounded contact shadows under ground units & infantry (call BEFORE drawing units).
    void drawGroundUnitShadows(SDL_Renderer* renderer,
                               const ScreenBorder* screenborder,
                               const std::vector<Tile*>& infantryTiles,
                               const std::vector<Tile*>& nonInfantryTiles,
                               bool observing,
                               int localTeam,
                               bool debug);

    /// 3. Dynamic quarter-res lightmap + direct additive bloom pass
    ///    (call AFTER air units / explosions, BEFORE UI / selection / fog).
    void drawLightingPass(SDL_Renderer* renderer,
                          const ScreenBorder* screenborder,
                          const Map* map,
                          int x1, int y1, int x2, int y2,
                          const std::vector<Tile*>& nonInfantryTiles,
                          const std::vector<Bullet*>& bullets,
                          const std::vector<Explosion*>& explosions,
                          bool citySimActive,
                          Uint32 gameCycleCount,
                          bool observing,
                          int localTeam,
                          bool debug);

    /// Convenience overload accepting Game's RobustList containers without copying.
    void drawLightingPass(SDL_Renderer* renderer,
                          const ScreenBorder* screenborder,
                          const Map* map,
                          int x1, int y1, int x2, int y2,
                          const std::vector<Tile*>& nonInfantryTiles,
                          const RobustList<Bullet*>& bullets,
                          const RobustList<Explosion*>& explosions,
                          bool citySimActive,
                          Uint32 gameCycleCount,
                          bool observing,
                          int localTeam,
                          bool debug);

private:
    struct BloomGlow {
        float x = 0.0f;
        float y = 0.0f;
        float radius = 0.0f;
        Uint8 r = 255;
        Uint8 g = 255;
        Uint8 b = 255;
        Uint8 a = 0;
    };

    struct TrackedExplosion {
        Coord pos;
        Uint32 firstSeenMs = 0;
        Uint32 lastSeenFrame = 0;
    };

    bool ensureTextures(SDL_Renderer* renderer);
    bool ensureLightmap(SDL_Renderer* renderer, int width, int height);
    void drawNineSliceShadow(SDL_Renderer* renderer, const SDL_Rect& dest, Uint8 alpha) const;

    void drawLightingPassImpl(SDL_Renderer* renderer,
                              const ScreenBorder* screenborder,
                              const Map* map,
                              int x1, int y1, int x2, int y2,
                              const std::vector<Tile*>& nonInfantryTiles,
                              const std::vector<const Bullet*>& bullets,
                              const std::vector<const Explosion*>& explosions,
                              bool citySimActive,
                              Uint32 gameCycleCount,
                              bool observing,
                              int localTeam,
                              bool debug);

    void drawRadialLightOnLightmap(SDL_Renderer* renderer,
                                   float boardX, float boardY,
                                   float boardRadius,
                                   const SDL_Rect& drawRect,
                                   float scaleX, float scaleY,
                                   Uint8 r, Uint8 g, Uint8 b, Uint8 a) const;

    void drawHeadlightConeOnLightmap(SDL_Renderer* renderer,
                                     float boardX, float boardY,
                                     float lengthPx, float widthPx,
                                     int drawnAngle,
                                     const SDL_Rect& drawRect,
                                     float scaleX, float scaleY,
                                     Uint8 r, Uint8 g, Uint8 b, Uint8 a) const;

    SDL_Renderer* cachedRenderer_ = nullptr;
    // Packed atlases keep shadow passes and lightmap passes each in a single GPU draw call.
    sdl2::texture_ptr shadowAtlasTex_;
    sdl2::texture_ptr lightAtlasTex_;

    sdl2::texture_ptr lightmapTex_;
    int lightmapW_ = 0;
    int lightmapH_ = 0;

    Uint32 frameCounter_ = 0;
    std::unordered_set<Uint32> seenObjectIDs_;
    std::unordered_map<std::uintptr_t, TrackedExplosion> trackedExplosions_;
    std::vector<BloomGlow> bloomQueue_;
    std::vector<const Bullet*> bulletScratch_;
    std::vector<const Explosion*> explosionScratch_;
};

#endif // HIGHRESLIGHTING_H
