/*
 *  This file is part of Dune Legacy / DuneCity.
 *
 *  Presentation-only progressive visual building damage decals for High Res mode.
 *  Builds one packed 6-cell RGBA decal atlas (scorch/cracks, roof breaches with
 *  exposed girders, and glowing fire fissures) so damaged buildings visibly show
 *  battle scars from <78% HP down to critical <25% HP with zero extra state.
 */

#include <HighResBuildingDamage.h>
#include <misc/SDL2pp.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace HighResBuildingDamage {
namespace {

constexpr int kCellSize = 96;
constexpr int kNumCells = 6; // 0-1: scorch+cracks, 2-3: heavy breach+girders, 4-5: critical fire fissure

SDL_Renderer* gCachedRenderer = nullptr;
sdl2::texture_ptr gDamageAtlas;

inline Uint32 hashU32(Uint32 x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

inline float hash01(Uint32 s) {
    return static_cast<float>(hashU32(s) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

inline Uint8 clampU8(float v) {
    return static_cast<Uint8>(std::clamp(std::lround(v), 0l, 255l));
}

inline float smoothNoise(float x, float y, Uint32 seed) {
    const int xi = static_cast<int>(std::floor(x));
    const int yi = static_cast<int>(std::floor(y));
    const float fx = x - static_cast<float>(xi);
    const float fy = y - static_cast<float>(yi);
    const float u = fx * fx * (3.0f - 2.0f * fx);
    const float v = fy * fy * (3.0f - 2.0f * fy);
    auto h = [&](int ix, int iy) {
        return hash01(static_cast<Uint32>(ix * 374761393 + iy * 668265263) ^ seed);
    };
    const float n00 = h(xi, yi);
    const float n10 = h(xi + 1, yi);
    const float n01 = h(xi, yi + 1);
    const float n11 = h(xi + 1, yi + 1);
    return (n00 * (1.0f - u) + n10 * u) * (1.0f - v)
         + (n01 * (1.0f - u) + n11 * u) * v;
}

inline float fbm(float x, float y, Uint32 seed) {
    return 0.55f * smoothNoise(x, y, seed)
         + 0.30f * smoothNoise(x * 2.1f + 3.7f, y * 2.1f + 1.9f, seed ^ 0x9e3779b9u)
         + 0.15f * smoothNoise(x * 4.3f + 7.1f, y * 4.3f + 5.3f, seed ^ 0x85ebca6bu);
}

bool ensureAtlas(SDL_Renderer* renderer) {
    if(!renderer) return false;
    if(gCachedRenderer != renderer) {
        gDamageAtlas.reset();
        gCachedRenderer = renderer;
    }
    if(gDamageAtlas) return true;

    const int atlasW = kCellSize * kNumCells;
    const int atlasH = kCellSize;
    sdl2::surface_ptr surf{SDL_CreateRGBSurfaceWithFormat(0, atlasW, atlasH, 32, SDL_PIXELFORMAT_RGBA32)};
    if(!surf) return false;

    SDL_LockSurface(surf.get());
    const SDL_PixelFormat* fmt = surf->format;
    auto* basePixels = static_cast<Uint8*>(surf->pixels);

    for(int cell = 0; cell < kNumCells; ++cell) {
        const Uint32 seed = 0x51A7BEEFu + static_cast<Uint32>(cell) * 0x9E3779B9u;
        const bool heavyBreach = (cell >= 2);
        const bool fireFissure = (cell >= 4);

        // Deterministic radial crack directions for this cell
        const int numCracks = heavyBreach ? 7 : 5;
        float crackAngles[8];
        for(int i = 0; i < numCracks; ++i) {
            crackAngles[i] = (static_cast<float>(i) / numCracks) * 6.2831853f
                           + (hash01(seed + i * 17u) - 0.5f) * 0.55f;
        }
        const float girderAngle = hash01(seed + 99u) * 3.14159f;
        const float cosG = std::cos(girderAngle);
        const float sinG = std::sin(girderAngle);

        for(int y = 0; y < kCellSize; ++y) {
            auto* row = reinterpret_cast<Uint32*>(basePixels + y * surf->pitch) + cell * kCellSize;
            const float ny = (static_cast<float>(y) + 0.5f - kCellSize * 0.5f) / (kCellSize * 0.5f);
            for(int x = 0; x < kCellSize; ++x) {
                const float nx = (static_cast<float>(x) + 0.5f - kCellSize * 0.5f) / (kCellSize * 0.5f);
                const float r = std::sqrt(nx * nx + ny * ny);
                const float n = fbm(nx * 3.4f + 2.0f, ny * 3.4f + 2.0f, seed);
                const float fine = smoothNoise(nx * 11.0f + 5.0f, ny * 11.0f + 5.0f, seed ^ 0x4321u);
                const float warpedR = r + (n - 0.5f) * 0.34f;

                float pr = 22.0f, pg = 18.0f, pb = 15.0f, pa = 0.0f;

                // 1. Charred blast soot & ash ring
                const float sootOuter = heavyBreach ? 0.94f : 0.86f;
                if(warpedR < sootOuter) {
                    const float t = 1.0f - (warpedR / sootOuter);
                    const float sootAlpha = std::pow(t, 1.45f) * (heavyBreach ? 0.88f : 0.68f) * (0.65f + 0.55f * n);
                    pa = std::max(pa, sootAlpha);
                    pr = 26.0f + fine * 18.0f;
                    pg = 21.0f + fine * 14.0f;
                    pb = 18.0f + fine * 12.0f;
                }

                // 2. Jagged radial armor/concrete fracture lines
                if(r > 0.06f && r < 0.88f) {
                    const float ang = std::atan2(ny, nx);
                    for(int i = 0; i < numCracks; ++i) {
                        float dAng = std::abs(ang - crackAngles[i]);
                        if(dAng > 3.1415926f) dAng = 6.2831853f - dAng;
                        const float wobble = (n - 0.5f) * 0.14f;
                        const float perpDist = std::abs(dAng + wobble) * r;
                        const float crackW = (heavyBreach ? 0.036f : 0.028f) * (1.0f - r * 0.55f);
                        if(perpDist < crackW) {
                            const float edgeFade = 1.0f - (perpDist / crackW);
                            const float crackA = edgeFade * (1.0f - r * 0.72f) * 0.92f;
                            if(crackA > pa * 0.7f) {
                                pa = std::max(pa, crackA);
                                pr = 10.0f; pg = 9.0f; pb = 8.0f;
                            }
                        } else if(perpDist < crackW * 2.1f && ny > 0.0f) {
                            // Subtle sunlit chipped rim along crack edge
                            const float rimA = (1.0f - (perpDist - crackW) / (crackW * 1.1f)) * (1.0f - r) * 0.28f;
                            if(rimA > pa) {
                                pa = rimA;
                                pr = 155.0f; pg = 142.0f; pb = 122.0f;
                            }
                        }
                    }
                }

                // 3. Heavy hull/roof breach crater + exposed steel girder bars
                if(heavyBreach && warpedR < 0.44f) {
                    const float inner = 1.0f - (warpedR / 0.44f);
                    pa = std::max(pa, std::clamp(0.75f + inner * 0.45f, 0.0f, 0.96f));
                    pr = 12.0f + fine * 10.0f;
                    pg = 11.0f + fine * 9.0f;
                    pb = 11.0f + fine * 9.0f;

                    // Twisted steel rebar/girder crossing the breach
                    const float gx = nx * cosG - ny * sinG;
                    const float gy = nx * sinG + ny * cosG;
                    if(std::abs(gy - 0.07f) < 0.045f || std::abs(gx + 0.05f) < 0.038f) {
                        pr = 118.0f + fine * 35.0f;
                        pg = 96.0f + fine * 28.0f;
                        pb = 82.0f + fine * 22.0f;
                        pa = 0.94f;
                    }
                }

                // 4. Critical glowing molten ember/fire core inside breach
                if(fireFissure && warpedR < 0.34f) {
                    const float core = 1.0f - (warpedR / 0.34f);
                    const float heat = std::clamp(core * (0.72f + 0.65f * fine), 0.0f, 1.0f);
                    if(heat > 0.25f) {
                        pa = std::max(pa, std::clamp(heat * 1.2f, 0.0f, 0.96f));
                        pr = 255.0f;
                        pg = 78.0f + heat * 165.0f;
                        pb = 12.0f + std::max(0.0f, heat - 0.55f) * 210.0f;
                    }
                }

                row[x] = SDL_MapRGBA(fmt, clampU8(pr), clampU8(pg), clampU8(pb), clampU8(pa * 255.0f));
            }
        }
    }

    SDL_UnlockSurface(surf.get());
    gDamageAtlas.reset(SDL_CreateTextureFromSurface(renderer, surf.get()));
    if(gDamageAtlas) {
        SDL_SetTextureBlendMode(gDamageAtlas.get(), SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(gDamageAtlas.get(), SDL_ScaleModeLinear);
    }
    return gDamageAtlas != nullptr;
}

} // namespace

void reset() {
    gDamageAtlas.reset();
    gCachedRenderer = nullptr;
}

void drawDamageOverlay(SDL_Renderer* renderer,
                       const SDL_Rect& dest,
                       Uint32 objectID,
                       int tilesX,
                       int tilesY,
                       float healthRatio,
                       Uint32 gameCycleCount) {
    if(!renderer || healthRatio >= 0.78f || dest.w <= 8 || dest.h <= 8) {
        return;
    }
    if(!ensureAtlas(renderer)) {
        return;
    }

    const float severity = std::clamp((0.78f - healthRatio) / 0.78f, 0.0f, 1.0f);
    const int area = std::max(1, tilesX * tilesY);
    const int baseSlots = (area >= 6) ? 5 : (area >= 4 ? 3 : 2);
    const int count = std::max(1, static_cast<int>(std::ceil(baseSlots * (0.35f + 0.65f * severity))));
    const Uint32 seedBase = hashU32(objectID * 2654435761u ^ 0xA511E9B3u);

    const float flicker = 0.84f + 0.16f * std::sin(static_cast<float>(gameCycleCount) * 0.24f
                                                   + static_cast<float>(objectID & 31u));

    for(int i = 0; i < count; ++i) {
        const Uint32 h = hashU32(seedBase + static_cast<Uint32>(i) * 0x9E3779B9u);
        const float u = 0.20f + 0.60f * hash01(h ^ 0x1111u);
        const float v = 0.20f + 0.60f * hash01(h ^ 0x2222u);

        int cell = i & 1; // 0-1: light cracks + scorch
        if(healthRatio < 0.28f && (i == 0 || (i == 2 && count >= 4))) {
            cell = 4 + (h & 1); // critical molten fire breach
        } else if(healthRatio < 0.52f && (i % 2 == 0)) {
            cell = 2 + (h & 1); // heavy blown-out breach + exposed girders
        }

        const float tileSpan = static_cast<float>(std::min(dest.w / std::max(1, tilesX),
                                                           dest.h / std::max(1, tilesY)));
        const float scale = (cell >= 2 ? 0.92f : 0.78f) * (0.85f + 0.30f * hash01(h ^ 0x3333u));
        const int sz = std::max(10, static_cast<int>(std::lround(tileSpan * scale)));

        SDL_Rect src{ cell * kCellSize, 0, kCellSize, kCellSize };
        SDL_Rect dst{
            dest.x + static_cast<int>(std::lround(dest.w * u)) - sz / 2,
            dest.y + static_cast<int>(std::lround(dest.h * v)) - sz / 2,
            sz, sz
        };
        // Keep damage decals cleanly inside the building's rendered footprint
        dst.x = std::clamp(dst.x, dest.x, std::max(dest.x, dest.x + dest.w - dst.w));
        dst.y = std::clamp(dst.y, dest.y, std::max(dest.y, dest.y + dest.h - dst.h));

        const float alphaScale = (cell >= 4)
            ? (0.95f * flicker)
            : std::clamp(0.55f + severity * 0.45f, 0.0f, 0.96f);
        SDL_SetTextureAlphaMod(gDamageAtlas.get(), clampU8(alphaScale * 255.0f));
        const double angle = static_cast<double>((h >> 8) & 3u) * 90.0;
        const SDL_RendererFlip flip = ((h >> 12) & 1u) ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE;
        SDL_RenderCopyEx(renderer, gDamageAtlas.get(), &src, &dst, angle, nullptr, flip);
    }
    SDL_SetTextureAlphaMod(gDamageAtlas.get(), 255);
}

} // namespace HighResBuildingDamage
