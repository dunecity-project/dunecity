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

#ifndef HIGHRESEFFECTS_H
#define HIGHRESEFFECTS_H

#include <DataTypes.h>
#include <misc/RobustList.h>
#include <misc/SDL2pp.h>

#include <array>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

class Map;
class ScreenBorder;
class Tile;
class Explosion;

/**
 * Presentation-only particle and desert atmosphere system for High Res graphics mode.
 *
 * Uses a fixed-capacity particle pool (zero per-frame heap churn) and a local
 * deterministic visual PRNG — strictly lockstep-safe with zero simulation mutation.
 */
class HighResEffects {
public:
    HighResEffects() = default;
    ~HighResEffects() = default;

    HighResEffects(const HighResEffects&) = delete;
    HighResEffects& operator=(const HighResEffects&) = delete;

    /// Clears all active particles, emission trackers, and cached timers.
    void reset();

    /// Update & emit visual-only particles from visible world state (call once per rendered frame).
    void update(const Map* map,
                const ScreenBorder* screenborder,
                const std::vector<Tile*>& nonInfantryTiles,
                const std::vector<Tile*>& deadUnitTiles,
                const std::vector<Explosion*>& explosions,
                Uint32 gameCycleCount,
                bool paused,
                bool observing,
                int localTeam,
                bool debug);

    /// Convenience overload accepting Game's RobustList<Explosion*> without copying.
    void update(const Map* map,
                const ScreenBorder* screenborder,
                const std::vector<Tile*>& nonInfantryTiles,
                const std::vector<Tile*>& deadUnitTiles,
                const RobustList<Explosion*>& explosions,
                Uint32 gameCycleCount,
                bool paused,
                bool observing,
                int localTeam,
                bool debug);

    /// Draw ground-level dust, spice plumes, and expanding explosion shockwaves.
    void drawGroundEffects(SDL_Renderer* renderer, const ScreenBorder* screenborder);

    /// Draw airborne smoke, embers/sparks, and subtle windblown desert sand streaks.
    void drawAirEffects(SDL_Renderer* renderer, const ScreenBorder* screenborder);

private:
    enum class Kind : Uint8 {
        DustPuff = 0,
        SpicePlume,
        Shockwave,
        SmokePuff,
        EmberSpark
    };

    struct Particle {
        Kind kind = Kind::DustPuff;
        float x = 0.0f;          // world coordinates
        float y = 0.0f;
        float vx = 0.0f;         // world units / sec
        float vy = 0.0f;
        float drag = 0.0f;       // velocity damping / sec
        float age = 0.0f;        // seconds
        float lifetime = 1.0f;   // seconds
        float startSize = 10.0f; // world units (diameter)
        float endSize = 20.0f;
        float rotation = 0.0f;   // degrees
        float rotSpeed = 0.0f;   // degrees / sec
        Uint8 r0 = 255, g0 = 255, b0 = 255;
        Uint8 r1 = 255, g1 = 255, b1 = 255;
        Uint8 maxAlpha = 180;
    };

    struct SandStreak {
        float u = 0.0f;        // normalized viewport X [0..1]
        float v = 0.0f;        // normalized viewport Y [0..1]
        float speedU = 0.08f;  // viewport widths / sec
        float speedV = 0.015f; // viewport heights / sec
        float lengthPx = 150.0f;
        float thicknessPx = 14.0f;
        Uint8 alpha = 18;
    };

    struct VehicleTrack {
        float lastX = 0.0f;
        float lastY = 0.0f;
        float dustAccum = 0.0f;
        float spiceAccum = 0.0f;
        float smokeAccum = 0.0f;
        Uint32 lastSeenFrame = 0;
    };

    struct StructureTrack {
        float smokeAccum = 0.0f;
        Uint32 lastSeenFrame = 0;
    };

    struct ExplosionTrack {
        Coord pos;
        Uint32 lastSeenFrame = 0;
    };

    static constexpr std::size_t kMaxParticles = 600;
    static constexpr std::size_t kNumSandStreaks = 22;

    void updateImpl(const Map* map,
                    const ScreenBorder* screenborder,
                    const std::vector<Tile*>& nonInfantryTiles,
                    const std::vector<Tile*>& deadUnitTiles,
                    const std::vector<const Explosion*>& explosions,
                    Uint32 gameCycleCount,
                    bool paused,
                    bool observing,
                    int localTeam,
                    bool debug);

    bool ensureTextures(SDL_Renderer* renderer);
    void initSandStreaks();
    void spawnParticle(const Particle& p);
    void spawnExplosionBurst(const Coord& worldPos, Uint32 explosionID, bool majorSite);

    // Local visual-only PRNG (xorshift32; never touches simulation RNG)
    Uint32 nextRand();
    float randFloat(float minVal, float maxVal);

    SDL_Renderer* cachedRenderer_ = nullptr;
    sdl2::texture_ptr softPuffTex_;
    sdl2::texture_ptr shockwaveRingTex_;
    sdl2::texture_ptr sparkTex_;
    sdl2::texture_ptr sandStreakTex_;

    std::array<Particle, kMaxParticles> particles_{};
    std::size_t activeCount_ = 0;
    std::size_t overwriteCursor_ = 0;

    std::array<SandStreak, kNumSandStreaks> sandStreaks_{};
    bool sandStreaksInitialized_ = false;

    Uint32 rngState_ = 0xA3C59AC3u;
    Uint32 lastUpdateTicks_ = 0;
    bool hasLastUpdateTicks_ = false;
    Uint32 frameCounter_ = 0;
    float deadSmokeAccum_ = 0.0f;

    std::unordered_map<Uint32, VehicleTrack> trackedVehicles_;
    std::unordered_map<Uint32, StructureTrack> trackedStructures_;
    std::unordered_map<std::uintptr_t, ExplosionTrack> trackedExplosions_;
    std::unordered_set<Uint32> seenStructureIDs_;
    std::vector<const Explosion*> explosionScratch_;
};

#endif // HIGHRESEFFECTS_H
