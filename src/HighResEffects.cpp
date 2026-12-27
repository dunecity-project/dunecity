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

#include <HighResEffects.h>

#include <Definitions.h>
#include <Explosion.h>
#include <Game.h>
#include <Map.h>
#include <ObjectBase.h>
#include <ObjectManager.h>
#include <ScreenBorder.h>
#include <Tile.h>
#include <data.h>
#include <globals.h>
#include <structures/StructureBase.h>
#include <units/Harvester.h>
#include <units/UnitBase.h>

#include <algorithm>
#include <cmath>

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;

constexpr std::array<float, NUM_ANGLES> kDirCos = {
    1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f
};
constexpr std::array<float, NUM_ANGLES> kDirSin = {
    0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f, 1.0f, 0.70710678f
};

inline Uint32 packRGBA(Uint8 r, Uint8 g, Uint8 b, Uint8 a) noexcept {
    return static_cast<Uint32>(r)
         | (static_cast<Uint32>(g) << 8)
         | (static_cast<Uint32>(b) << 16)
         | (static_cast<Uint32>(a) << 24);
}

inline Uint8 clampByte(float v) noexcept {
    return static_cast<Uint8>(std::clamp(v, 0.0f, 255.0f));
}

inline Uint8 lerpByte(Uint8 a, Uint8 b, float t) noexcept {
    return clampByte(static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * t);
}

inline float smoothstep(float edge0, float edge1, float x) noexcept {
    if(edge1 <= edge0) return x < edge0 ? 0.0f : 1.0f;
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

sdl2::texture_ptr createStaticRGBA(SDL_Renderer* renderer,
                                   int w, int h,
                                   const std::vector<Uint32>& pixels,
                                   SDL_BlendMode blendMode) {
    sdl2::texture_ptr tex{SDL_CreateTexture(renderer,
                                            SDL_PIXELFORMAT_ABGR8888,
                                            SDL_TEXTUREACCESS_STATIC,
                                            w, h)};
    if(!tex) return nullptr;
    SDL_UpdateTexture(tex.get(), nullptr, pixels.data(), w * static_cast<int>(sizeof(Uint32)));
    SDL_SetTextureBlendMode(tex.get(), blendMode);
    SDL_SetTextureScaleMode(tex.get(), SDL_ScaleModeLinear);
    return tex;
}

struct DustColor {
    Uint8 r0, g0, b0;
    Uint8 r1, g1, b1;
    bool valid = true;
};

DustColor dustColorForTile(const Tile* pTile) noexcept {
    if(!pTile) return {222, 188, 128, 210, 178, 124, true};
    if(pTile->isConcrete() || pTile->isRoad()) {
        return {0, 0, 0, 0, 0, 0, false};
    }
    if(pTile->isSpice() || pTile->isSpiceBloom()) {
        if(pTile->isGreenSpice()) {
            return {135, 198, 92, 118, 168, 86, true};
        }
        if(pTile->isRedSpice()) {
            return {222, 108, 72, 194, 96, 68, true};
        }
        if(pTile->isPaleLilacSpice()) {
            return {204, 174, 216, 184, 162, 196, true};
        }
        if(pTile->isWhiteSpice()) {
            return {236, 232, 222, 216, 212, 204, true};
        }
        // Classic cinnamon-orange Arrakis spice
        return {224, 142, 62, 206, 134, 68, true};
    }
    if(pTile->isRock()) {
        return {192, 182, 164, 176, 168, 154, true};
    }
    // Sand & Dunes
    return {230, 196, 134, 214, 184, 132, true};
}

bool isStructureExploredOnScreen(const StructureBase* pStructure,
                                 const ScreenBorder* screenborder,
                                 const Map* map,
                                 bool observing,
                                 int localTeam,
                                 bool debug) {
    if(!pStructure || !screenborder || !map) return false;
    const Coord& loc = pStructure->getLocation();
    const Coord& size = pStructure->getStructureSize();
    for(int x = loc.x; x < loc.x + size.x; ++x) {
        for(int y = loc.y; y < loc.y + size.y; ++y) {
            if(!map->tileExists(x, y)) continue;
            if(!screenborder->isTileInsideScreen(Coord(x, y))) continue;
            if(debug || observing || map->getTile(x, y)->isExploredByTeam(localTeam)) {
                return true;
            }
        }
    }
    return false;
}

struct ScopedClipRect {
    SDL_Renderer* renderer = nullptr;
    bool hadClip = false;
    SDL_Rect prevClip{};
    bool active = false;

    ScopedClipRect(SDL_Renderer* r, const SDL_Rect& clip, bool enable) : renderer(r) {
        if(!renderer || !enable) return;
        hadClip = (SDL_RenderIsClipEnabled(renderer) == SDL_TRUE);
        if(hadClip) {
            SDL_RenderGetClipRect(renderer, &prevClip);
        }
        SDL_RenderSetClipRect(renderer, &clip);
        active = true;
    }

    ~ScopedClipRect() {
        if(!active || !renderer) return;
        if(hadClip) {
            SDL_RenderSetClipRect(renderer, &prevClip);
        } else {
            SDL_RenderSetClipRect(renderer, nullptr);
        }
    }
};

} // namespace

void HighResEffects::reset() {
    activeCount_ = 0;
    overwriteCursor_ = 0;
    sandStreaksInitialized_ = false;
    hasLastUpdateTicks_ = false;
    lastUpdateTicks_ = 0;
    frameCounter_ = 0;
    deadSmokeAccum_ = 0.0f;
    trackedVehicles_.clear();
    trackedStructures_.clear();
    trackedExplosions_.clear();
    seenStructureIDs_.clear();
    explosionScratch_.clear();
}

Uint32 HighResEffects::nextRand() {
    Uint32 x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x ? x : 0xA3C59AC3u;
    return rngState_;
}

float HighResEffects::randFloat(float minVal, float maxVal) {
    const float unit = static_cast<float>(nextRand() & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    return minVal + (maxVal - minVal) * unit;
}

void HighResEffects::initSandStreaks() {
    for(SandStreak& s : sandStreaks_) {
        s.u = randFloat(0.0f, 1.0f);
        s.v = randFloat(0.0f, 1.0f);
        s.speedU = randFloat(0.045f, 0.115f);
        s.speedV = randFloat(-0.022f, -0.008f);
        s.lengthPx = randFloat(115.0f, 225.0f);
        s.thicknessPx = randFloat(10.0f, 22.0f);
        s.alpha = static_cast<Uint8>(randFloat(14.0f, 26.0f));
    }
    sandStreaksInitialized_ = true;
}

bool HighResEffects::ensureTextures(SDL_Renderer* renderer) {
    if(!renderer) return false;
    if(cachedRenderer_ != renderer) {
        softPuffTex_.reset();
        shockwaveRingTex_.reset();
        sparkTex_.reset();
        sandStreakTex_.reset();
        cachedRenderer_ = renderer;
    }

    if(softPuffTex_ && shockwaveRingTex_ && sparkTex_ && sandStreakTex_) {
        return true;
    }

    // 1. Multi-lobe organic cloud/dust/smoke puff (64x64)
    {
        constexpr int S = 64;
        std::vector<Uint32> px(S * S, 0);
        const float half = 0.5f * static_cast<float>(S);
        struct Lobe { float cx, cy, r, w; };
        constexpr Lobe lobes[4] = {
            { 0.00f,  0.00f, 0.72f, 0.85f},
            {-0.22f, -0.14f, 0.52f, 0.55f},
            { 0.24f, -0.08f, 0.50f, 0.52f},
            { 0.04f,  0.22f, 0.52f, 0.50f}
        };
        for(int y = 0; y < S; ++y) {
            const float ny = ((static_cast<float>(y) + 0.5f) - half) / half;
            for(int x = 0; x < S; ++x) {
                const float nx = ((static_cast<float>(x) + 0.5f) - half) / half;
                const float edgeDist = std::sqrt(nx * nx + ny * ny);
                const float edgeMask = 1.0f - smoothstep(0.76f, 0.98f, edgeDist);
                float density = 0.0f;
                for(const Lobe& l : lobes) {
                    const float dx = (nx - l.cx) / l.r;
                    const float dy = (ny - l.cy) / l.r;
                    const float d2 = dx * dx + dy * dy;
                    if(d2 < 1.0f) {
                        const float f = 1.0f - d2;
                        density = std::max(density, f * f * l.w);
                    }
                }
                const float a = std::clamp(density * edgeMask * 1.15f, 0.0f, 1.0f);
                // Subtle self-shading (brighter upper-left, slightly cooler lower-right)
                const float shade = std::clamp(0.92f - 0.10f * nx - 0.12f * ny, 0.76f, 1.0f);
                const Uint8 c = clampByte(shade * 255.0f);
                px[y * S + x] = packRGBA(c, c, c, clampByte(a * 255.0f));
            }
        }
        softPuffTex_ = createStaticRGBA(renderer, S, S, px, SDL_BLENDMODE_BLEND);
    }

    // 2. Expanding explosion shockwave ring (64x64, additive)
    {
        constexpr int S = 64;
        std::vector<Uint32> px(S * S, 0);
        const float half = 0.5f * static_cast<float>(S);
        for(int y = 0; y < S; ++y) {
            const float ny = ((static_cast<float>(y) + 0.5f) - half) / half;
            for(int x = 0; x < S; ++x) {
                const float nx = ((static_cast<float>(x) + 0.5f) - half) / half;
                const float r = std::sqrt(nx * nx + ny * ny);
                float v = 0.0f;
                if(r < 0.98f) {
                    // Crisp bright outer shock crest + soft trailing inner glow
                    const float ringDelta = (r - 0.80f) / 0.14f;
                    const float ring = std::exp(-ringDelta * ringDelta * 2.2f);
                    const float inner = (r < 0.80f) ? (0.18f * smoothstep(0.30f, 0.80f, r)) : 0.0f;
                    const float outerCut = 1.0f - smoothstep(0.88f, 0.98f, r);
                    v = std::clamp((ring + inner) * outerCut, 0.0f, 1.0f);
                }
                const Uint8 c = clampByte(v * 255.0f);
                px[y * S + x] = packRGBA(c, c, c, 255);
            }
        }
        shockwaveRingTex_ = createStaticRGBA(renderer, S, S, px, SDL_BLENDMODE_ADD);
    }

    // 3. Hot flying spark / ember streak (32x32, additive, oriented along +X)
    {
        constexpr int S = 32;
        std::vector<Uint32> px(S * S, 0);
        const float half = 0.5f * static_cast<float>(S);
        for(int y = 0; y < S; ++y) {
            const float ny = ((static_cast<float>(y) + 0.5f) - half) / (half * 0.36f);
            for(int x = 0; x < S; ++x) {
                const float nx = ((static_cast<float>(x) + 0.5f) - half) / (half * 0.90f);
                const float d2 = nx * nx + ny * ny;
                float v = 0.0f;
                if(d2 < 1.0f) {
                    const float t = 1.0f - d2;
                    v = t * t;
                }
                const Uint8 c = clampByte(v * 255.0f);
                px[y * S + x] = packRGBA(c, c, c, 255);
            }
        }
        sparkTex_ = createStaticRGBA(renderer, S, S, px, SDL_BLENDMODE_ADD);
    }

    // 4. Tapered translucent desert windblown sand wisp (128x16)
    {
        constexpr int W = 128;
        constexpr int H = 16;
        std::vector<Uint32> px(W * H, 0);
        const float halfW = 0.5f * static_cast<float>(W);
        const float halfH = 0.5f * static_cast<float>(H);
        for(int y = 0; y < H; ++y) {
            const float ny = ((static_cast<float>(y) + 0.5f) - halfH) / halfH;
            const float yEnv = std::max(0.0f, 1.0f - ny * ny);
            for(int x = 0; x < W; ++x) {
                const float nx = ((static_cast<float>(x) + 0.5f) - halfW) / halfW;
                const float xEnv = std::max(0.0f, 1.0f - nx * nx);
                const float wave = 0.85f + 0.15f * std::sin(nx * 5.0f + ny * 2.0f);
                const float a = std::clamp(xEnv * yEnv * yEnv * wave, 0.0f, 1.0f);
                px[y * W + x] = packRGBA(255, 255, 255, clampByte(a * 255.0f));
            }
        }
        sandStreakTex_ = createStaticRGBA(renderer, W, H, px, SDL_BLENDMODE_BLEND);
    }

    return softPuffTex_ && shockwaveRingTex_ && sparkTex_ && sandStreakTex_;
}

void HighResEffects::spawnParticle(const Particle& p) {
    if(activeCount_ < kMaxParticles) {
        particles_[activeCount_++] = p;
        return;
    }

    // Pool is full: overwrite a non-shockwave slot in round-robin order so
    // explosion shockwaves remain crisp during massive battles.
    for(std::size_t attempts = 0; attempts < kMaxParticles; ++attempts) {
        const std::size_t idx = overwriteCursor_;
        overwriteCursor_ = (overwriteCursor_ + 1) % kMaxParticles;
        if(particles_[idx].kind != Kind::Shockwave || p.kind == Kind::Shockwave) {
            particles_[idx] = p;
            return;
        }
    }
    particles_[overwriteCursor_] = p;
    overwriteCursor_ = (overwriteCursor_ + 1) % kMaxParticles;
}

void HighResEffects::spawnExplosionBurst(const Coord& worldPos, bool majorSite) {
    const float wx = static_cast<float>(worldPos.x);
    const float wy = static_cast<float>(worldPos.y);

    // 1. Subtle, fast-fading warm heat-ripple only on major blasts (no bland soap-bubble rings)
    if(majorSite) {
        Particle ring;
        ring.kind = Kind::Shockwave;
        ring.x = wx;
        ring.y = wy;
        ring.lifetime = 0.24f;
        ring.startSize = static_cast<float>(TILESIZE) * 0.45f;
        ring.endSize = static_cast<float>(TILESIZE) * 3.1f;
        ring.r0 = 255; ring.g0 = 212; ring.b0 = 128;
        ring.r1 = 220; ring.g1 = 96;  ring.b1 = 28;
        ring.maxAlpha = 78;
        spawnParticle(ring);
    }

    // 2. Varied directional fiery sub-bursts (asymmetric orange/amber fireball puffs)
    const int firePuffs = majorSite ? 6 : 4;
    for(int i = 0; i < firePuffs; ++i) {
        const float angle = randFloat(0.0f, 2.0f * kPi);
        const float dist = randFloat(4.0f, majorSite ? 22.0f : 14.0f);
        const float speed = randFloat(18.0f, majorSite ? 68.0f : 44.0f);
        Particle fp;
        fp.kind = Kind::EmberSpark;
        fp.x = wx + std::cos(angle) * dist;
        fp.y = wy + std::sin(angle) * dist;
        fp.vx = std::cos(angle) * speed;
        fp.vy = std::sin(angle) * speed - randFloat(6.0f, 20.0f);
        fp.drag = randFloat(3.8f, 5.5f);
        fp.lifetime = randFloat(0.18f, majorSite ? 0.42f : 0.30f);
        fp.startSize = randFloat(20.0f, 34.0f) * (majorSite ? 1.25f : 0.95f);
        fp.endSize = randFloat(8.0f, 16.0f);
        fp.r0 = 255; fp.g0 = static_cast<Uint8>(randFloat(175.0f, 240.0f)); fp.b0 = static_cast<Uint8>(randFloat(45.0f, 125.0f));
        fp.r1 = 215; fp.g1 = static_cast<Uint8>(randFloat(48.0f, 92.0f));   fp.b1 = 14;
        fp.maxAlpha = majorSite ? 195 : 170;
        spawnParticle(fp);
    }

    // 3. Flying incandescent sparks & shrapnel embers (air layer, additive)
    const int sparkCount = majorSite ? 22 : 13;
    for(int i = 0; i < sparkCount; ++i) {
        const float angle = randFloat(0.0f, 2.0f * kPi);
        const float speed = randFloat(65.0f, majorSite ? 255.0f : 185.0f);
        Particle sp;
        sp.kind = Kind::EmberSpark;
        sp.x = wx + randFloat(-8.0f, 8.0f);
        sp.y = wy + randFloat(-8.0f, 8.0f);
        sp.vx = std::cos(angle) * speed;
        sp.vy = std::sin(angle) * speed - randFloat(18.0f, 58.0f);
        sp.drag = randFloat(2.2f, 4.0f);
        sp.lifetime = randFloat(0.26f, majorSite ? 0.78f : 0.56f);
        sp.startSize = randFloat(9.0f, 17.0f);
        sp.endSize = randFloat(3.0f, 7.0f);
        sp.r0 = 255; sp.g0 = static_cast<Uint8>(randFloat(205.0f, 248.0f)); sp.b0 = static_cast<Uint8>(randFloat(90.0f, 165.0f));
        sp.r1 = 245; sp.g1 = static_cast<Uint8>(randFloat(68.0f, 118.0f));  sp.b1 = 18;
        sp.maxAlpha = 235;
        spawnParticle(sp);
    }

    // 4. Turbulent dark billowing explosion smoke (air layer, varied grays & soot)
    const int smokeCount = majorSite ? 10 : 6;
    for(int i = 0; i < smokeCount; ++i) {
        const float angle = randFloat(0.0f, 2.0f * kPi);
        const float dist = randFloat(5.0f, majorSite ? 30.0f : 18.0f);
        Particle sm;
        sm.kind = Kind::SmokePuff;
        sm.x = wx + std::cos(angle) * dist;
        sm.y = wy + std::sin(angle) * dist;
        sm.vx = std::cos(angle) * randFloat(10.0f, 30.0f) + 14.0f; // Arrakis wind NE
        sm.vy = std::sin(angle) * randFloat(8.0f, 22.0f) - randFloat(18.0f, 38.0f);
        sm.drag = 0.85f;
        sm.lifetime = randFloat(1.10f, majorSite ? 2.30f : 1.70f);
        sm.startSize = randFloat(24.0f, 38.0f) * (majorSite ? 1.28f : 1.0f);
        sm.endSize = randFloat(62.0f, 94.0f) * (majorSite ? 1.32f : 1.05f);
        sm.rotation = randFloat(0.0f, 360.0f);
        sm.rotSpeed = randFloat(-38.0f, 38.0f);
        const Uint8 soot = static_cast<Uint8>(randFloat(32.0f, 62.0f));
        sm.r0 = soot; sm.g0 = static_cast<Uint8>(soot * 0.90f); sm.b0 = static_cast<Uint8>(soot * 0.84f);
        sm.r1 = 112;  sm.g1 = 104; sm.b1 = 96;
        sm.maxAlpha = majorSite ? 148 : 120;
        spawnParticle(sm);
    }
}

void HighResEffects::update(const Map* map,
                            const ScreenBorder* screenborder,
                            const std::vector<Tile*>& nonInfantryTiles,
                            const std::vector<Tile*>& deadUnitTiles,
                            const std::vector<Explosion*>& explosions,
                            Uint32 gameCycleCount,
                            bool paused,
                            bool observing,
                            int localTeam,
                            bool debug) {
    explosionScratch_.clear();
    explosionScratch_.reserve(explosions.size());
    for(const Explosion* e : explosions) {
        if(e) explosionScratch_.push_back(e);
    }
    updateImpl(map, screenborder, nonInfantryTiles, deadUnitTiles, explosionScratch_,
               gameCycleCount, paused, observing, localTeam, debug);
}

void HighResEffects::update(const Map* map,
                            const ScreenBorder* screenborder,
                            const std::vector<Tile*>& nonInfantryTiles,
                            const std::vector<Tile*>& deadUnitTiles,
                            const RobustList<Explosion*>& explosions,
                            Uint32 gameCycleCount,
                            bool paused,
                            bool observing,
                            int localTeam,
                            bool debug) {
    explosionScratch_.clear();
    for(const Explosion* e : explosions) {
        if(e) explosionScratch_.push_back(e);
    }
    updateImpl(map, screenborder, nonInfantryTiles, deadUnitTiles, explosionScratch_,
               gameCycleCount, paused, observing, localTeam, debug);
}

void HighResEffects::updateImpl(const Map* map,
                                const ScreenBorder* screenborder,
                                const std::vector<Tile*>& nonInfantryTiles,
                                const std::vector<Tile*>& deadUnitTiles,
                                const std::vector<const Explosion*>& explosions,
                                Uint32 /*gameCycleCount*/,
                                bool paused,
                                bool observing,
                                int localTeam,
                                bool debug) {
    if(!sandStreaksInitialized_) {
        initSandStreaks();
    }

    const Uint32 nowTicks = SDL_GetTicks();
    float dt = 0.016f;
    if(hasLastUpdateTicks_) {
        const Uint32 elapsed = nowTicks - lastUpdateTicks_;
        dt = std::clamp(static_cast<float>(elapsed) * 0.001f, 0.0f, 0.050f);
    }
    lastUpdateTicks_ = nowTicks;
    hasLastUpdateTicks_ = true;

    if(paused) {
        return;
    }

    ++frameCounter_;

    // ------------------------------------------------------------------
    // 1. Advance existing particles (swap-with-last removal)
    // ------------------------------------------------------------------
    std::size_t i = 0;
    while(i < activeCount_) {
        Particle& p = particles_[i];
        p.age += dt;
        if(p.age >= p.lifetime) {
            particles_[i] = particles_[--activeCount_];
            continue;
        }

        if(p.drag > 0.0f) {
            const float damp = std::max(0.0f, 1.0f - p.drag * dt);
            p.vx *= damp;
            p.vy *= damp;
        }

        // Gentle Arrakis wind + buoyancy on smoke/spice/embers
        if(p.kind == Kind::SmokePuff) {
            p.vx += 10.0f * dt;
            p.vy -= 14.0f * dt;
        } else if(p.kind == Kind::SpicePlume) {
            p.vx += 12.0f * dt;
            p.vy -= 8.0f * dt;
        } else if(p.kind == Kind::EmberSpark) {
            p.vy += 42.0f * dt; // subtle gravity arc
        }

        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.rotation += p.rotSpeed * dt;
        ++i;
    }

    // ------------------------------------------------------------------
    // 2. Advance subtle viewport sand streaks
    // ------------------------------------------------------------------
    for(SandStreak& s : sandStreaks_) {
        s.u += s.speedU * dt;
        s.v += s.speedV * dt;
        if(s.u > 1.15f) {
            s.u -= 1.30f;
            s.v = randFloat(0.0f, 1.0f);
        }
        if(s.v < -0.10f) {
            s.v += 1.20f;
        } else if(s.v > 1.10f) {
            s.v -= 1.20f;
        }
    }

    if(!map || !screenborder) return;

    // ------------------------------------------------------------------
    // 3. Vehicle dust, harvester spice plumes, damaged vehicle & building smoke
    // ------------------------------------------------------------------
    seenStructureIDs_.clear();
    const ObjectManager* objMgr = currentGame ? &currentGame->getObjectManager() : nullptr;

    for(const Tile* pTile : nonInfantryTiles) {
        if(!pTile) continue;

        // Damaged structures: layered rising smoke + occasional embers
        if(pTile->hasANonInfantryGroundObject()) {
            const ObjectBase* pObj = pTile->getNonInfantryGroundObject();
            if(pObj && pObj->isAStructure() && seenStructureIDs_.insert(pObj->getObjectID()).second) {
                const auto* pStructure = static_cast<const StructureBase*>(pObj);
                const int maxHP = pStructure->getMaxHealth();
                const float hp = pStructure->getHealth().toFloat();
                if(maxHP > 0 && hp < static_cast<float>(maxHP) * 0.55f
                   && isStructureExploredOnScreen(pStructure, screenborder, map, observing, localTeam, debug)) {
                    StructureTrack& tr = trackedStructures_[pStructure->getObjectID()];
                    tr.lastSeenFrame = frameCounter_;
                    const float severity = std::clamp(1.0f - (hp / (static_cast<float>(maxHP) * 0.55f)), 0.15f, 1.0f);
                    const float interval = 0.28f - 0.16f * severity;
                    tr.smokeAccum += dt;
                    if(tr.smokeAccum >= interval) {
                        tr.smokeAccum -= interval;
                        const Coord& loc = pStructure->getLocation();
                        const Coord& size = pStructure->getStructureSize();
                        const float spanX = static_cast<float>(size.x * TILESIZE);
                        const float spanY = static_cast<float>(size.y * TILESIZE);
                        const float sx = static_cast<float>(loc.x * TILESIZE) + spanX * randFloat(0.22f, 0.78f);
                        const float sy = static_cast<float>(loc.y * TILESIZE) + spanY * randFloat(0.20f, 0.72f);

                        Particle sm;
                        sm.kind = Kind::SmokePuff;
                        sm.x = sx;
                        sm.y = sy;
                        sm.vx = randFloat(6.0f, 16.0f);
                        sm.vy = -randFloat(18.0f, 34.0f);
                        sm.drag = 0.35f;
                        sm.lifetime = randFloat(1.35f, 2.25f);
                        sm.startSize = randFloat(16.0f, 26.0f);
                        sm.endSize = randFloat(46.0f, 70.0f);
                        sm.rotation = randFloat(0.0f, 360.0f);
                        sm.rotSpeed = randFloat(-22.0f, 22.0f);
                        sm.r0 = 54;  sm.g0 = 50;  sm.b0 = 46;
                        sm.r1 = 112; sm.g1 = 106; sm.b1 = 100;
                        sm.maxAlpha = clampByte(74.0f + 44.0f * severity);
                        spawnParticle(sm);

                        // Occasional glowing rising embers when severely burning
                        if(severity > 0.35f && (nextRand() % 3u) == 0u) {
                            Particle emb;
                            emb.kind = Kind::EmberSpark;
                            emb.x = sx + randFloat(-5.0f, 5.0f);
                            emb.y = sy + randFloat(-4.0f, 4.0f);
                            emb.vx = randFloat(-14.0f, 26.0f);
                            emb.vy = -randFloat(38.0f, 76.0f);
                            emb.drag = 0.85f;
                            emb.lifetime = randFloat(0.45f, 0.90f);
                            emb.startSize = randFloat(8.0f, 13.0f);
                            emb.endSize = 3.5f;
                            emb.r0 = 255; emb.g0 = 205; emb.b0 = 88;
                            emb.r1 = 255; emb.g1 = 88;  emb.b1 = 22;
                            emb.maxAlpha = 215;
                            spawnParticle(emb);
                        }
                    }
                }
            }
        }

        // Ground vehicles: dust trails, harvester spice plumes, badly damaged smoke
        if(!objMgr) continue;
        if(!debug && !observing && pTile->isFoggedByTeam(localTeam)) continue;

        for(Uint32 objectID : pTile->getNonInfantryGroundObjectList()) {
            const ObjectBase* pObj = objMgr->getObject(objectID);
            if(!pObj || !pObj->isAUnit() || !pObj->isAGroundUnit() || pObj->isInfantry()) continue;
            if(isSandwormUnit(pObj->getItemID())) continue;
            if(!debug && !observing && !pObj->isVisible(localTeam)) continue;
            if(pTile->getLocation() != pObj->getLocation()) continue;

            const auto* pUnit = static_cast<const UnitBase*>(pObj);
            const float ux = pUnit->getRealX().toFloat();
            const float uy = pUnit->getRealY().toFloat();
            const int dir = pUnit->getAngle() & 7;

            auto [it, inserted] = trackedVehicles_.try_emplace(objectID);
            VehicleTrack& tr = it->second;
            tr.lastSeenFrame = frameCounter_;

            if(inserted) {
                tr.lastX = ux;
                tr.lastY = uy;
                tr.dustAccum = randFloat(0.0f, 0.08f);
                tr.spiceAccum = randFloat(0.0f, 0.08f);
                tr.smokeAccum = randFloat(0.0f, 0.14f);
            } else {
                const float dx = ux - tr.lastX;
                const float dy = uy - tr.lastY;
                const float moved = std::sqrt(dx * dx + dy * dy);
                tr.lastX = ux;
                tr.lastY = uy;

                // Vehicle dust when actually moving across non-slab/road ground
                if(moved > 0.35f || pUnit->isMoving()) {
                    const DustColor dc = dustColorForTile(pTile);
                    if(dc.valid) {
                        tr.dustAccum += std::max(moved, dt * 24.0f);
                        constexpr float kEmitDist = 11.0f;
                        if(tr.dustAccum >= kEmitDist) {
                            tr.dustAccum = std::fmod(tr.dustAccum, kEmitDist);
                            const float backX = ux - kDirCos[dir] * 18.0f + randFloat(-7.0f, 7.0f);
                            const float backY = uy - kDirSin[dir] * 18.0f + randFloat(-7.0f, 7.0f);

                            Particle dust;
                            dust.kind = Kind::DustPuff;
                            dust.x = backX;
                            dust.y = backY;
                            dust.vx = -kDirCos[dir] * randFloat(8.0f, 18.0f) + randFloat(-5.0f, 9.0f);
                            dust.vy = -kDirSin[dir] * randFloat(8.0f, 18.0f) + randFloat(-7.0f, 5.0f);
                            dust.drag = 1.9f;
                            dust.lifetime = randFloat(0.45f, 0.78f);
                            dust.startSize = randFloat(12.0f, 19.0f);
                            dust.endSize = randFloat(28.0f, 40.0f);
                            dust.rotation = randFloat(0.0f, 360.0f);
                            dust.rotSpeed = randFloat(-45.0f, 45.0f);
                            dust.r0 = dc.r0; dust.g0 = dc.g0; dust.b0 = dc.b0;
                            dust.r1 = dc.r1; dust.g1 = dc.g1; dust.b1 = dc.b1;
                            dust.maxAlpha = pUnit->isTracked() ? 84 : 70;
                            spawnParticle(dust);
                        }
                    }
                }
            }

            // Harvester swirling spice plumes while actively harvesting
            if(const auto* pHarv = dynamic_cast<const Harvester*>(pUnit)) {
                if(pHarv->isHarvesting()) {
                    tr.spiceAccum += dt;
                    constexpr float kSpiceInterval = 0.085f;
                    if(tr.spiceAccum >= kSpiceInterval) {
                        tr.spiceAccum -= kSpiceInterval;
                        const DustColor sc = dustColorForTile(pTile);
                        const float backX = ux - kDirCos[dir] * 22.0f + randFloat(-9.0f, 9.0f);
                        const float backY = uy - kDirSin[dir] * 22.0f + randFloat(-9.0f, 9.0f);

                        Particle plume;
                        plume.kind = Kind::SpicePlume;
                        plume.x = backX;
                        plume.y = backY;
                        plume.vx = -kDirCos[dir] * randFloat(14.0f, 28.0f) + randFloat(-8.0f, 12.0f);
                        plume.vy = -kDirSin[dir] * randFloat(14.0f, 28.0f) - randFloat(4.0f, 14.0f);
                        plume.drag = 1.15f;
                        plume.lifetime = randFloat(0.70f, 1.15f);
                        plume.startSize = randFloat(16.0f, 24.0f);
                        plume.endSize = randFloat(40.0f, 56.0f);
                        plume.rotation = randFloat(0.0f, 360.0f);
                        plume.rotSpeed = randFloat(-55.0f, 55.0f);
                        plume.r0 = sc.valid ? sc.r0 : 228;
                        plume.g0 = sc.valid ? sc.g0 : 146;
                        plume.b0 = sc.valid ? sc.b0 : 60;
                        plume.r1 = sc.valid ? sc.r1 : 210;
                        plume.g1 = sc.valid ? sc.g1 : 132;
                        plume.b1 = sc.valid ? sc.b1 : 64;
                        plume.maxAlpha = 104;
                        spawnParticle(plume);
                    }
                }
            }

            // Badly damaged ground unit smoke + occasional sparks
            if(pUnit->isBadlyDamaged()) {
                tr.smokeAccum += dt;
                constexpr float kUnitSmokeInterval = 0.17f;
                if(tr.smokeAccum >= kUnitSmokeInterval) {
                    tr.smokeAccum -= kUnitSmokeInterval;
                    Particle sm;
                    sm.kind = Kind::SmokePuff;
                    sm.x = ux + randFloat(-6.0f, 6.0f);
                    sm.y = uy + randFloat(-6.0f, 6.0f);
                    sm.vx = randFloat(4.0f, 14.0f);
                    sm.vy = -randFloat(16.0f, 28.0f);
                    sm.drag = 0.45f;
                    sm.lifetime = randFloat(0.90f, 1.50f);
                    sm.startSize = randFloat(11.0f, 17.0f);
                    sm.endSize = randFloat(30.0f, 44.0f);
                    sm.rotation = randFloat(0.0f, 360.0f);
                    sm.rotSpeed = randFloat(-28.0f, 28.0f);
                    sm.r0 = 60;  sm.g0 = 56;  sm.b0 = 52;
                    sm.r1 = 118; sm.g1 = 112; sm.b1 = 106;
                    sm.maxAlpha = 94;
                    spawnParticle(sm);

                    if((nextRand() % 4u) == 0u) {
                        Particle sp;
                        sp.kind = Kind::EmberSpark;
                        sp.x = ux + randFloat(-4.0f, 4.0f);
                        sp.y = uy + randFloat(-4.0f, 4.0f);
                        sp.vx = randFloat(-18.0f, 24.0f);
                        sp.vy = -randFloat(32.0f, 60.0f);
                        sp.drag = 1.2f;
                        sp.lifetime = randFloat(0.30f, 0.58f);
                        sp.startSize = randFloat(7.0f, 11.0f);
                        sp.endSize = 3.0f;
                        sp.r0 = 255; sp.g0 = 212; sp.b0 = 96;
                        sp.r1 = 255; sp.g1 = 98;  sp.b1 = 24;
                        sp.maxAlpha = 200;
                        spawnParticle(sp);
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------------
    // 4. Subtle lingering smoke from recently dead units / battle rubble
    // ------------------------------------------------------------------
    if(!deadUnitTiles.empty()) {
        deadSmokeAccum_ += dt;
        constexpr float kDeadSmokeInterval = 0.22f;
        if(deadSmokeAccum_ >= kDeadSmokeInterval) {
            deadSmokeAccum_ = std::fmod(deadSmokeAccum_, kDeadSmokeInterval);
            const Tile* pTile = deadUnitTiles[nextRand() % deadUnitTiles.size()];
            if(pTile && pTile->hasDeadUnits()
               && (debug || observing || !pTile->isFoggedByTeam(localTeam))) {
                const Coord center = pTile->getCenterPoint();
                Particle sm;
                sm.kind = Kind::SmokePuff;
                sm.x = static_cast<float>(center.x) + randFloat(-14.0f, 14.0f);
                sm.y = static_cast<float>(center.y) + randFloat(-14.0f, 14.0f);
                sm.vx = randFloat(5.0f, 13.0f);
                sm.vy = -randFloat(12.0f, 22.0f);
                sm.drag = 0.4f;
                sm.lifetime = randFloat(1.0f, 1.7f);
                sm.startSize = randFloat(10.0f, 16.0f);
                sm.endSize = randFloat(26.0f, 38.0f);
                sm.rotation = randFloat(0.0f, 360.0f);
                sm.rotSpeed = randFloat(-20.0f, 20.0f);
                sm.r0 = 84;  sm.g0 = 78;  sm.b0 = 72;
                sm.r1 = 128; sm.g1 = 122; sm.b1 = 114;
                sm.maxAlpha = 64;
                spawnParticle(sm);
            }
        }
    }

    // ------------------------------------------------------------------
    // 5. One-time Explosion Bursts (shockwave + flying sparks + smoke)
    // ------------------------------------------------------------------
    int burstsThisFrame = 0;
    constexpr int kMaxBurstsPerFrame = 6;
    for(const Explosion* pExp : explosions) {
        if(!pExp) continue;
        const Coord pos = pExp->getPosition();
        const int tx = pos.x / TILESIZE;
        const int ty = pos.y / TILESIZE;
        const Tile* pTile = map->tileExists(tx, ty) ? map->getTile(tx, ty) : nullptr;
        if(!debug && !observing) {
            if(!pTile || !pTile->isExploredByTeam(localTeam) || pTile->isFoggedByTeam(localTeam)) {
                continue;
            }
        }

        const auto key = reinterpret_cast<std::uintptr_t>(pExp);
        auto it = trackedExplosions_.find(key);
        if(it == trackedExplosions_.end() || it->second.pos != pos) {
            trackedExplosions_[key] = ExplosionTrack{pos, frameCounter_};
            if(burstsThisFrame < kMaxBurstsPerFrame
               && screenborder->isInsideScreen(pos, Coord(TILESIZE * 4, TILESIZE * 4))) {
                const bool majorSite = pTile
                    && (pTile->getDestroyedStructureTile() != DestroyedStructure_None || pTile->hasAStructure());
                spawnExplosionBurst(pos, majorSite);
                ++burstsThisFrame;
            }
        } else {
            it->second.lastSeenFrame = frameCounter_;
        }
    }

    // Prune stale trackers
    for(auto it = trackedVehicles_.begin(); it != trackedVehicles_.end(); ) {
        if(it->second.lastSeenFrame != frameCounter_) {
            it = trackedVehicles_.erase(it);
        } else {
            ++it;
        }
    }
    for(auto it = trackedStructures_.begin(); it != trackedStructures_.end(); ) {
        if(it->second.lastSeenFrame != frameCounter_) {
            it = trackedStructures_.erase(it);
        } else {
            ++it;
        }
    }
    for(auto it = trackedExplosions_.begin(); it != trackedExplosions_.end(); ) {
        if(it->second.lastSeenFrame != frameCounter_) {
            it = trackedExplosions_.erase(it);
        } else {
            ++it;
        }
    }
}

void HighResEffects::drawGroundEffects(SDL_Renderer* renderer, const ScreenBorder* screenborder) {
    if(!renderer || !screenborder || activeCount_ == 0) return;
    if(!ensureTextures(renderer)) return;

    const SDL_Rect drawRect = screenborder->getDrawingRect();
    ScopedClipRect clip(renderer, drawRect, !screenborder->drawsOffscreen());

    const float worldToScreenScale = static_cast<float>(
        std::max(1, screenborder->world2screenX(TILESIZE) - screenborder->world2screenX(0)))
        / static_cast<float>(TILESIZE);

    // 1. Dust puffs & harvester spice plumes
    for(std::size_t i = 0; i < activeCount_; ++i) {
        const Particle& p = particles_[i];
        if(p.kind != Kind::DustPuff && p.kind != Kind::SpicePlume) continue;

        const float t = std::clamp(p.age / p.lifetime, 0.0f, 1.0f);
        const float fadeIn = smoothstep(0.0f, 0.15f, t);
        const float fadeOut = 1.0f - smoothstep(0.25f, 1.0f, t);
        const Uint8 alpha = clampByte(static_cast<float>(p.maxAlpha) * fadeIn * fadeOut);
        if(alpha == 0) continue;

        const float sizePx = (p.startSize + (p.endSize - p.startSize) * t) * worldToScreenScale;
        const int w = std::max(2, static_cast<int>(std::lround(sizePx)));
        const int sx = screenborder->world2screenX(p.x);
        const int sy = screenborder->world2screenY(p.y);
        if(sx + w < drawRect.x || sx - w > drawRect.x + drawRect.w
           || sy + w < drawRect.y || sy - w > drawRect.y + drawRect.h) {
            continue;
        }

        SDL_SetTextureColorMod(softPuffTex_.get(),
                               lerpByte(p.r0, p.r1, t),
                               lerpByte(p.g0, p.g1, t),
                               lerpByte(p.b0, p.b1, t));
        SDL_SetTextureAlphaMod(softPuffTex_.get(), alpha);
        SDL_Rect dst{sx - w / 2, sy - w / 2, w, w};
        SDL_RenderCopyEx(renderer, softPuffTex_.get(), nullptr, &dst,
                         static_cast<double>(p.rotation), nullptr, SDL_FLIP_NONE);
    }

    // 2. Expanding explosion shockwave rings (additive)
    for(std::size_t i = 0; i < activeCount_; ++i) {
        const Particle& p = particles_[i];
        if(p.kind != Kind::Shockwave) continue;

        const float t = std::clamp(p.age / p.lifetime, 0.0f, 1.0f);
        const float expand = 1.0f - (1.0f - t) * (1.0f - t); // ease-out expansion
        const float fade = (1.0f - t) * (1.0f - t);
        const Uint8 alpha = clampByte(static_cast<float>(p.maxAlpha) * fade);
        if(alpha == 0) continue;

        const float sizePx = (p.startSize + (p.endSize - p.startSize) * expand) * worldToScreenScale;
        const int w = std::max(4, static_cast<int>(std::lround(sizePx)));
        const int sx = screenborder->world2screenX(p.x);
        const int sy = screenborder->world2screenY(p.y);
        if(sx + w < drawRect.x || sx - w > drawRect.x + drawRect.w
           || sy + w < drawRect.y || sy - w > drawRect.y + drawRect.h) {
            continue;
        }

        SDL_SetTextureColorMod(shockwaveRingTex_.get(),
                               lerpByte(p.r0, p.r1, t),
                               lerpByte(p.g0, p.g1, t),
                               lerpByte(p.b0, p.b1, t));
        SDL_SetTextureAlphaMod(shockwaveRingTex_.get(), alpha);
        SDL_Rect dst{sx - w / 2, sy - w / 2, w, w};
        SDL_RenderCopy(renderer, shockwaveRingTex_.get(), nullptr, &dst);
    }
}

void HighResEffects::drawAirEffects(SDL_Renderer* renderer, const ScreenBorder* screenborder) {
    if(!renderer || !screenborder) return;
    if(!ensureTextures(renderer)) return;
    if(!sandStreaksInitialized_) {
        initSandStreaks();
    }

    const SDL_Rect drawRect = screenborder->getDrawingRect();
    ScopedClipRect clip(renderer, drawRect, !screenborder->drawsOffscreen());

    const float worldToScreenScale = static_cast<float>(
        std::max(1, screenborder->world2screenX(TILESIZE) - screenborder->world2screenX(0)))
        / static_cast<float>(TILESIZE);

    // 1. Rising billowing smoke puffs
    for(std::size_t i = 0; i < activeCount_; ++i) {
        const Particle& p = particles_[i];
        if(p.kind != Kind::SmokePuff) continue;

        const float t = std::clamp(p.age / p.lifetime, 0.0f, 1.0f);
        const float fadeIn = smoothstep(0.0f, 0.16f, t);
        const float fadeOut = 1.0f - smoothstep(0.32f, 1.0f, t);
        const Uint8 alpha = clampByte(static_cast<float>(p.maxAlpha) * fadeIn * fadeOut);
        if(alpha == 0) continue;

        const float sizePx = (p.startSize + (p.endSize - p.startSize) * t) * worldToScreenScale;
        const int w = std::max(3, static_cast<int>(std::lround(sizePx)));
        const int sx = screenborder->world2screenX(p.x);
        const int sy = screenborder->world2screenY(p.y);
        if(sx + w < drawRect.x || sx - w > drawRect.x + drawRect.w
           || sy + w < drawRect.y || sy - w > drawRect.y + drawRect.h) {
            continue;
        }

        SDL_SetTextureColorMod(softPuffTex_.get(),
                               lerpByte(p.r0, p.r1, t),
                               lerpByte(p.g0, p.g1, t),
                               lerpByte(p.b0, p.b1, t));
        SDL_SetTextureAlphaMod(softPuffTex_.get(), alpha);
        SDL_Rect dst{sx - w / 2, sy - w / 2, w, w};
        SDL_RenderCopyEx(renderer, softPuffTex_.get(), nullptr, &dst,
                         static_cast<double>(p.rotation), nullptr, SDL_FLIP_NONE);
    }

    // 2. Hot flying sparks & burning embers (additive)
    for(std::size_t i = 0; i < activeCount_; ++i) {
        const Particle& p = particles_[i];
        if(p.kind != Kind::EmberSpark) continue;

        const float t = std::clamp(p.age / p.lifetime, 0.0f, 1.0f);
        const float fade = 1.0f - t * t;
        const Uint8 alpha = clampByte(static_cast<float>(p.maxAlpha) * fade);
        if(alpha == 0) continue;

        const float lenPx = std::max(4.0f, (p.startSize + (p.endSize - p.startSize) * t) * worldToScreenScale);
        const int w = static_cast<int>(std::lround(lenPx));
        const int h = std::max(2, static_cast<int>(std::lround(lenPx * 0.42f)));
        const int sx = screenborder->world2screenX(p.x);
        const int sy = screenborder->world2screenY(p.y);
        if(sx + w < drawRect.x || sx - w > drawRect.x + drawRect.w
           || sy + w < drawRect.y || sy - w > drawRect.y + drawRect.h) {
            continue;
        }

        const double angleDeg = static_cast<double>(std::atan2(p.vy, p.vx) * kRadToDeg);
        SDL_SetTextureColorMod(sparkTex_.get(),
                               lerpByte(p.r0, p.r1, t),
                               lerpByte(p.g0, p.g1, t),
                               lerpByte(p.b0, p.b1, t));
        SDL_SetTextureAlphaMod(sparkTex_.get(), alpha);
        SDL_Rect dst{sx - w / 2, sy - h / 2, w, h};
        SDL_RenderCopyEx(renderer, sparkTex_.get(), nullptr, &dst, angleDeg, nullptr, SDL_FLIP_NONE);
    }

    // 3. Subtle windblown Arrakis sand streaks across viewport
    SDL_SetTextureColorMod(sandStreakTex_.get(), 238, 214, 168);
    constexpr double kStreakAngleDeg = -9.5;
    for(const SandStreak& s : sandStreaks_) {
        const int cx = drawRect.x + static_cast<int>(std::lround(s.u * static_cast<float>(drawRect.w)));
        const int cy = drawRect.y + static_cast<int>(std::lround(s.v * static_cast<float>(drawRect.h)));
        const int w = static_cast<int>(std::lround(s.lengthPx));
        const int h = static_cast<int>(std::lround(s.thicknessPx));
        SDL_SetTextureAlphaMod(sandStreakTex_.get(), s.alpha);
        SDL_Rect dst{cx - w / 2, cy - h / 2, w, h};
        SDL_RenderCopyEx(renderer, sandStreakTex_.get(), nullptr, &dst, kStreakAngleDeg, nullptr, SDL_FLIP_NONE);
    }
}
