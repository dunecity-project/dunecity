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

#include <HighResTerrain.h>

#include <Map.h>
#include <ScreenBorder.h>
#include <Tile.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

constexpr float kPi = 3.14159265358979323846f;

inline Uint32 hashCoords(int x, int y, Uint32 salt) noexcept {
    Uint32 h = static_cast<Uint32>(x) * 374761393u
             + static_cast<Uint32>(y) * 668265263u
             + salt * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

inline float hash01(int x, int y, Uint32 salt) noexcept {
    return static_cast<float>(hashCoords(x, y, salt) & 0x00FFFFFFu) / 16777216.0f;
}

inline float smoothstep(float e0, float e1, float x) noexcept {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float lerp(float a, float b, float t) noexcept {
    return a + (b - a) * t;
}

float valueNoise(float u, float v, int freq, Uint32 seed) noexcept {
    const float gx = u * static_cast<float>(freq);
    const float gy = v * static_cast<float>(freq);
    const int x0 = static_cast<int>(std::floor(gx));
    const int y0 = static_cast<int>(std::floor(gy));
    const float fx = gx - static_cast<float>(x0);
    const float fy = gy - static_cast<float>(y0);
    const float sx = fx * fx * (3.0f - 2.0f * fx);
    const float sy = fy * fy * (3.0f - 2.0f * fy);

    const float c00 = hash01(x0,     y0,     seed);
    const float c10 = hash01(x0 + 1, y0,     seed);
    const float c01 = hash01(x0,     y0 + 1, seed);
    const float c11 = hash01(x0 + 1, y0 + 1, seed);

    return lerp(lerp(c00, c10, sx), lerp(c01, c11, sx), sy);
}

float fbmNoise(float u, float v, Uint32 seed) noexcept {
    return 0.45f * valueNoise(u, v, 3, seed)
         + 0.25f * valueNoise(u, v, 6, seed + 131u)
         + 0.18f * valueNoise(u, v, 14, seed + 317u)
         + 0.12f * valueNoise(u, v, 32, seed + 613u);
}

/// Smoothly fades to 0 near tile borders so variation decals never introduce grid seams.
inline float interiorFade(float u, float v, float margin = 0.18f) noexcept {
    const float fx = smoothstep(0.0f, margin, u) * smoothstep(0.0f, margin, 1.0f - u);
    const float fy = smoothstep(0.0f, margin, v) * smoothstep(0.0f, margin, 1.0f - v);
    return fx * fy;
}

sdl2::texture_ptr createTextureFromRGBA(SDL_Renderer* renderer,
                                        int width,
                                        int height,
                                        const std::vector<Uint8>& rgba) {
    sdl2::surface_ptr surface{
        SDL_CreateRGBSurfaceWithFormat(0, width, height, 32, SDL_PIXELFORMAT_RGBA32)
    };
    if(!surface) {
        return nullptr;
    }

    {
        sdl2::surface_lock lock(surface.get());
        auto* dst = static_cast<Uint8*>(lock.pixels());
        const int rowBytes = width * 4;
        for(int y = 0; y < height; ++y) {
            std::copy_n(rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(rowBytes),
                        rowBytes,
                        dst + static_cast<size_t>(y) * static_cast<size_t>(surface->pitch));
        }
    }

    sdl2::texture_ptr tex{ SDL_CreateTextureFromSurface(renderer, surface.get()) };
    if(!tex) {
        return nullptr;
    }

    SDL_SetTextureBlendMode(tex.get(), SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(tex.get(), SDL_ScaleModeLinear);
    return tex;
}

void fillSandVariantRGBA(int size, int variant, std::vector<Uint8>& rgba) {
    rgba.assign(static_cast<size_t>(size) * static_cast<size_t>(size) * 4u, 0);
    const Uint32 seed = 0x5A1D0001u + static_cast<Uint32>(variant) * 977u;

    // Distinct Arrakis desert feature flavors per variant:
    //   0, 3, 6: wind-scour sand ripples & subtle sunlit/ochre drift streaks
    //   1, 4:    broad organic warm/pale tonal desert sand patches
    //   2, 5:    weathered desert pebble & coarse gravel scatter clusters
    //   7:       angled wind-scoured ochre scour band with granular grit
    const int mode = variant % 4;
    const bool hasPebbles = (variant == 2 || variant == 5);
    const bool warmPatch = (variant % 2 == 0);
    const float driftAngle = (0.42f + 0.21f * static_cast<float>(variant)) * kPi;
    const float ca = std::cos(driftAngle);
    const float sa = std::sin(driftAngle);

    struct Pebble { float cx, cy, r; };
    std::array<Pebble, 7> pebbles{};
    if(hasPebbles) {
        for(int i = 0; i < 7; ++i) {
            pebbles[static_cast<size_t>(i)] = {
                0.22f + 0.56f * hash01(i, variant, seed + 19u),
                0.22f + 0.56f * hash01(variant, i, seed + 53u),
                0.018f + 0.022f * hash01(i + 7, variant + 3, seed + 91u)
            };
        }
    }

    for(int y = 0; y < size; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
        for(int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size);
            const float border = interiorFade(u, v, 0.17f);
            if(border <= 0.001f) continue;

            const float n = fbmNoise(u, v, seed);
            const float grit = valueNoise(u, v, 56, seed + 881u);
            const float du = u - 0.5f;
            const float dv = v - 0.5f;
            const float proj = du * ca + dv * sa;
            const float ripple = 0.5f + 0.5f * std::sin((proj * 5.5f + n * 1.5f) * kPi);

            float r = warmPatch ? 168.0f : 248.0f;
            float g = warmPatch ? 124.0f : 220.0f;
            float b = warmPatch ? 66.0f  : 158.0f;
            float a = 0.0f;

            if(mode == 1) {
                // Broad soft sunlit or ochre desert sand tonal drift
                a = smoothstep(0.24f, 0.78f, n) * (0.76f + 0.24f * grit) * border * 0.84f;
            } else {
                // Wind-carved sand ripple drift or scour streak
                a = (0.30f + 0.70f * ripple) * smoothstep(0.26f, 0.76f, n) * (0.70f + 0.30f * grit) * border * 0.82f;
            }

            if(hasPebbles) {
                for(const auto& p : pebbles) {
                    const float dx = u - p.cx;
                    const float dy = v - p.cy;
                    const float d = std::sqrt(dx * dx + dy * dy);
                    if(d < p.r * 1.65f) {
                        const float core = 1.0f - smoothstep(p.r * 0.50f, p.r * 1.08f, d);
                        const float side = (dx + dy) / std::max(p.r, 0.001f);
                        const float pr = side < 0.0f ? 212.0f : 112.0f;
                        const float pg = side < 0.0f ? 180.0f : 86.0f;
                        const float pb = side < 0.0f ? 132.0f : 56.0f;
                        const float pa = core * border * 0.94f;
                        if(pa > a) {
                            r = lerp(r, pr, pa);
                            g = lerp(g, pg, pa);
                            b = lerp(b, pb, pa);
                            a = pa;
                        }
                    }
                }
            }

            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4u;
            rgba[idx + 0] = static_cast<Uint8>(std::clamp(r, 0.0f, 255.0f));
            rgba[idx + 1] = static_cast<Uint8>(std::clamp(g, 0.0f, 255.0f));
            rgba[idx + 2] = static_cast<Uint8>(std::clamp(b, 0.0f, 255.0f));
            rgba[idx + 3] = static_cast<Uint8>(std::clamp(a * 255.0f, 0.0f, 255.0f));
        }
    }
}

void fillRockVariantRGBA(int size, int variant, std::vector<Uint8>& rgba) {
    rgba.assign(static_cast<size_t>(size) * static_cast<size_t>(size) * 4u, 0);
    const Uint32 seed = 0xB0C40001u + static_cast<Uint32>(variant) * 1301u;

    // Alternate between hairline fractures, mineral veins, weathered shadow pockets,
    // and wind-blown sand-dust crevices.
    const int mode = variant % 4;
    const float crackAng = (0.15f + 0.22f * static_cast<float>(variant)) * kPi;
    const float ca = std::cos(crackAng);
    const float sa = std::sin(crackAng);
    const float ox = 0.34f + 0.32f * hash01(variant, 1, seed);
    const float oy = 0.34f + 0.32f * hash01(variant, 2, seed);

    for(int y = 0; y < size; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
        for(int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size);
            const float border = interiorFade(u, v, 0.16f);
            if(border <= 0.001f) continue;

            const float n = fbmNoise(u, v, seed);
            const float warp = (valueNoise(u, v, 5, seed + 41u) - 0.5f) * 0.16f;

            float r = 72.0f, g = 56.0f, b = 42.0f, a = 0.0f;

            if(mode == 0 || mode == 1) {
                // Crisp 144px weathered rock fissure / hairline fracture with sunlit lip
                const float dx = u - ox;
                const float dy = v - oy;
                const float along = dx * ca + dy * sa;
                const float perp = -dx * sa + dy * ca + warp;
                const float lenMask = 1.0f - smoothstep(0.14f, 0.36f, std::abs(along));
                const float crack = (1.0f - smoothstep(0.003f, 0.015f, std::abs(perp))) * lenMask;
                const float hiLip = (1.0f - smoothstep(0.008f, 0.026f, std::abs(perp - 0.013f))) * lenMask * 0.65f;

                if(mode == 0) {
                    // Dark hairline fracture + bright sunlit sandstone lip
                    r = lerp(58.0f, 198.0f, hiLip);
                    g = lerp(46.0f, 172.0f, hiLip);
                    b = lerp(34.0f, 134.0f, hiLip);
                    a = std::max(crack, hiLip * 0.75f) * border;
                } else {
                    // Pale desert mineral/quartz vein
                    r = 198.0f;
                    g = 176.0f;
                    b = 142.0f;
                    a = crack * border * 0.82f;
                }
            } else if(mode == 2) {
                // Granular wind-blown sunlit sand dust resting in a bedrock hollow
                const float grit = valueNoise(u, v, 48, seed + 709u);
                const float patch = smoothstep(0.42f, 0.80f, n) * (0.68f + 0.32f * grit);
                r = 216.0f;
                g = 180.0f;
                b = 118.0f;
                a = patch * border * 0.74f;
            } else {
                // Crisp weathered mineral grain patch / sandstone depression
                const float grit = valueNoise(u, v, 48, seed + 719u);
                const float patch = smoothstep(0.38f, 0.78f, n) * (0.65f + 0.35f * grit);
                r = 72.0f;
                g = 58.0f;
                b = 43.0f;
                a = patch * border * 0.72f;
            }

            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4u;
            rgba[idx + 0] = static_cast<Uint8>(std::clamp(r, 0.0f, 255.0f));
            rgba[idx + 1] = static_cast<Uint8>(std::clamp(g, 0.0f, 255.0f));
            rgba[idx + 2] = static_cast<Uint8>(std::clamp(b, 0.0f, 255.0f));
            rgba[idx + 3] = static_cast<Uint8>(std::clamp(a * 255.0f, 0.0f, 255.0f));
        }
    }
}

void fillSpiceVariantRGBA(int size, int variant, std::vector<Uint8>& rgba) {
    rgba.assign(static_cast<size_t>(size) * static_cast<size_t>(size) * 4u, 0);
    const Uint32 seed = 0x5B1CE001u + static_cast<Uint32>(variant) * 1733u;
    const bool brightDrift = (variant % 2 == 0);
    const bool windStreak = ((variant / 2) % 2 == 0);
    const float ang = (0.35f + 0.20f * static_cast<float>(variant)) * kPi;
    const float ca = std::cos(ang);
    const float sa = std::sin(ang);

    for(int y = 0; y < size; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
        for(int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size);
            const float border = interiorFade(u, v, 0.17f);
            if(border <= 0.001f) continue;

            const float wu = u + (valueNoise(u, v, 3, seed + 17u) - 0.5f) * 0.26f;
            const float wv = v + (valueNoise(u, v, 3, seed + 71u) - 0.5f) * 0.26f;
            const float swirl = fbmNoise(wu, wv, seed);
            const float speck = valueNoise(u, v, 56, seed + 199u);
            const float proj = (u - 0.5f) * ca + (v - 0.5f) * sa;
            const float streak = windStreak
                ? (0.45f + 0.55f * (0.5f + 0.5f * std::sin((proj * 4.5f + swirl * 1.6f) * kPi)))
                : 1.0f;

            // Neutral bright-warm / deep-shadow granular modulation so it works harmoniously
            // across standard orange spice AND Tornie green/red/lilac/white spice!
            const float r = brightDrift ? 252.0f : 42.0f;
            const float g = brightDrift ? 236.0f : 26.0f;
            const float b = brightDrift ? 206.0f : 18.0f;
            const float a = smoothstep(0.28f, 0.80f, swirl) * streak * (0.55f + 0.45f * speck) * border * 0.82f;

            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4u;
            rgba[idx + 0] = static_cast<Uint8>(r);
            rgba[idx + 1] = static_cast<Uint8>(g);
            rgba[idx + 2] = static_cast<Uint8>(b);
            rgba[idx + 3] = static_cast<Uint8>(std::clamp(a * 255.0f, 0.0f, 255.0f));
        }
    }
}

enum class CliffShadowKind {
    SouthEdge,       // Rock is North of this tile -> shadow along top edge
    EastEdge,        // Rock is West of this tile  -> shadow along left edge
    SouthEastCorner  // Rock is NW of this tile    -> soft rounded corner shadow at top-left
};

void fillCliffShadowRGBA(int size, CliffShadowKind kind, std::vector<Uint8>& rgba) {
    rgba.assign(static_cast<size_t>(size) * static_cast<size_t>(size) * 4u, 0);

    for(int y = 0; y < size; ++y) {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(size);
        for(int x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(size);

            float shadow = 0.0f;
            if(kind == CliffShadowKind::SouthEdge) {
                // Organic subtle waviness matching the rock mesa cliff edge
                const float wave = 0.03f * std::sin(u * 2.0f * kPi) + 0.015f * std::cos(u * 4.0f * kPi);
                const float reach = 0.24f + wave;
                const float t = std::clamp(v / reach, 0.0f, 1.0f);
                shadow = 0.5f * (1.0f + std::cos(kPi * t));
                shadow = shadow * shadow * 0.34f;
            } else if(kind == CliffShadowKind::EastEdge) {
                const float wave = 0.03f * std::sin(v * 2.0f * kPi) + 0.015f * std::cos(v * 4.0f * kPi);
                const float reach = 0.24f + wave;
                const float t = std::clamp(u / reach, 0.0f, 1.0f);
                shadow = 0.5f * (1.0f + std::cos(kPi * t));
                shadow = shadow * shadow * 0.34f;
            } else {
                const float d = std::sqrt(u * u + v * v);
                const float t = std::clamp(d / 0.26f, 0.0f, 1.0f);
                shadow = 0.5f * (1.0f + std::cos(kPi * t));
                shadow = shadow * shadow * 0.28f;
            }

            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(size) + static_cast<size_t>(x)) * 4u;
            // Warm deep desert umber shadow (never muddy cold gray)
            rgba[idx + 0] = 48;
            rgba[idx + 1] = 32;
            rgba[idx + 2] = 18;
            rgba[idx + 3] = static_cast<Uint8>(std::clamp(shadow * 255.0f, 0.0f, 255.0f));
        }
    }
}

void blitTileIntoAtlas(std::vector<Uint8>& atlas, int atlasW, int dstX, int dstY,
                       const std::vector<Uint8>& tile, int tileSize) {
    const int rowBytes = tileSize * 4;
    for(int y = 0; y < tileSize; ++y) {
        std::copy_n(tile.data() + static_cast<size_t>(y) * static_cast<size_t>(rowBytes),
                    rowBytes,
                    atlas.data() + (static_cast<size_t>(dstY + y) * static_cast<size_t>(atlasW) + static_cast<size_t>(dstX)) * 4u);
    }
}

} // namespace

void HighResTerrain::reset() {
    atlasTex_.reset();
    cachedRenderer_ = nullptr;
}

SDL_Rect HighResTerrain::slotRect(int slotIndex) const noexcept {
    const int stride = detailPixels_ + 2 * kAtlasGutter;
    const int col = slotIndex % kAtlasCols;
    const int row = slotIndex / kAtlasCols;
    return SDL_Rect{
        col * stride + kAtlasGutter,
        row * stride + kAtlasGutter,
        detailPixels_,
        detailPixels_
    };
}

bool HighResTerrain::ensureTextures(SDL_Renderer* renderer) {
    if(renderer == nullptr) {
        return false;
    }

    if(cachedRenderer_ == renderer && atlasTex_ != nullptr) {
        return true;
    }

    reset();
    cachedRenderer_ = renderer;

    // True-HD 144x144 oversampled micro-detail tiles packed into one atlas texture
    // with 2px transparent gutters so linear filtering never bleeds across cells.
    detailPixels_ = kTilePixels * 3;
    const int stride = detailPixels_ + 2 * kAtlasGutter;
    const int atlasW = kAtlasCols * stride;
    const int atlasH = kAtlasRows * stride;
    std::vector<Uint8> atlasRGBA(static_cast<size_t>(atlasW) * static_cast<size_t>(atlasH) * 4u, 0);
    std::vector<Uint8> cellRGBA;

    auto placeSlot = [&](int slot) {
        const SDL_Rect r = slotRect(slot);
        blitTileIntoAtlas(atlasRGBA, atlasW, r.x, r.y, cellRGBA, detailPixels_);
    };

    for(int i = 0; i < kNumSandVariants; ++i) {
        fillSandVariantRGBA(detailPixels_, i, cellRGBA);
        placeSlot(i);
    }
    for(int i = 0; i < kNumRockVariants; ++i) {
        fillRockVariantRGBA(detailPixels_, i, cellRGBA);
        placeSlot(kNumSandVariants + i);
    }
    for(int i = 0; i < kNumSpiceVariants; ++i) {
        fillSpiceVariantRGBA(detailPixels_, i, cellRGBA);
        placeSlot(kNumSandVariants + kNumRockVariants + i);
    }
    const int cliffBase = kNumSandVariants + kNumRockVariants + kNumSpiceVariants;
    fillCliffShadowRGBA(detailPixels_, CliffShadowKind::SouthEdge, cellRGBA);
    placeSlot(cliffBase + 0);
    fillCliffShadowRGBA(detailPixels_, CliffShadowKind::EastEdge, cellRGBA);
    placeSlot(cliffBase + 1);
    fillCliffShadowRGBA(detailPixels_, CliffShadowKind::SouthEastCorner, cellRGBA);
    placeSlot(cliffBase + 2);

    atlasTex_ = createTextureFromRGBA(renderer, atlasW, atlasH, atlasRGBA);
    if(!atlasTex_) {
        reset();
        return false;
    }

    return true;
}

void HighResTerrain::drawGroundDetailPass(SDL_Renderer* renderer,
                                          const Map* map,
                                          const ScreenBorder* screenborder,
                                          int x1, int y1, int x2, int y2,
                                          int drawnTileSize,
                                          bool observing,
                                          int localTeam) {
    if(!renderer || !map || !screenborder || drawnTileSize <= 0) {
        return;
    }
    if(!ensureTextures(renderer)) {
        return;
    }

    const int minX = std::max(0, x1);
    const int minY = std::max(0, y1);
    const int maxX = std::min(map->getSizeX(), x2);
    const int maxY = std::min(map->getSizeY(), y2);

    SDL_Texture* const atlas = atlasTex_.get();
    constexpr int kSandSlotBase = 0;
    constexpr int kRockSlotBase = kNumSandVariants;
    constexpr int kSpiceSlotBase = kNumSandVariants + kNumRockVariants;
    Uint8 currentAlpha = 255;
    SDL_SetTextureAlphaMod(atlas, 255);

    auto drawVariant = [&](int slot, Uint8 alpha, Uint32 h, const SDL_Rect& dest) {
        if(currentAlpha != alpha) {
            SDL_SetTextureAlphaMod(atlas, alpha);
            currentAlpha = alpha;
        }
        const double angle = static_cast<double>((h >> 14) & 3u) * 90.0;
        const SDL_RendererFlip flip = ((h >> 16) & 1u) ? SDL_FLIP_HORIZONTAL : SDL_FLIP_NONE;
        const SDL_Rect src = slotRect(slot);
        SDL_RenderCopyEx(renderer, atlas, &src, &dest, angle, nullptr, flip);
    };

    for(int tx = minX; tx < maxX; ++tx) {
        const int screenX = screenborder->world2screenX(tx * TILESIZE);

        for(int ty = minY; ty < maxY; ++ty) {
            const Tile* tile = map->getTile(tx, ty);
            if(!tile) {
                continue;
            }

            if(!observing && localTeam >= 0 && !tile->isExploredByTeam(localTeam)) {
                continue;
            }

            // Skip tiles covered by structures, concrete slabs, roads, or destroyed rubble so those stay crisp.
            if(tile->isConcrete() || tile->isRoad()
               || tile->hasAStructure()
               || tile->getDestroyedStructureTile() != DestroyedStructure_None) {
                continue;
            }

            const Uint32 h = hashCoords(tx, ty, 0x9E3779B9u);
            const int coverageRoll = static_cast<int>(h % 100u);
            const int screenY = screenborder->world2screenY(ty * TILESIZE);
            const SDL_Rect dest = { screenX, screenY, drawnTileSize, drawnTileSize };

            // All micro-detail tiles fade smoothly to alpha=0 well inside tile borders,
            // breaking up macro tiling homogeneity across sand, dunes, rock, mesas, and spice
            // without ever introducing square tile seams.
            if(tile->isSpice()) {
                if(coverageRoll < 78) {
                    const int variant = static_cast<int>((h >> 8) % static_cast<Uint32>(kNumSpiceVariants));
                    const Uint8 alpha = static_cast<Uint8>(36u + ((h >> 20) % 42u)); // 36..77
                    drawVariant(kSpiceSlotBase + variant, alpha, h, dest);
                }
            } else if(tile->getType() == Terrain_Sand) {
                if(coverageRoll < 68) {
                    const int variant = static_cast<int>((h >> 8) % static_cast<Uint32>(kNumSandVariants));
                    const Uint8 alpha = static_cast<Uint8>(30u + ((h >> 20) % 36u)); // 30..65
                    drawVariant(kSandSlotBase + variant, alpha, h, dest);
                }
            } else if(tile->getType() == Terrain_Dunes) {
                if(coverageRoll < 56) {
                    // Use smooth wind-scour & tonal drift sand variants (skip pebble clusters on dunes)
                    static constexpr std::array<int, 6> kDuneSandSlots = { 0, 1, 3, 4, 6, 7 };
                    const int variant = kDuneSandSlots[static_cast<size_t>((h >> 8) % kDuneSandSlots.size())];
                    const Uint8 alpha = static_cast<Uint8>(22u + ((h >> 20) % 28u)); // 22..49
                    drawVariant(kSandSlotBase + variant, alpha, h, dest);
                }
            } else if(tile->getType() == Terrain_Rock) {
                const bool fullRock = (tile->getTerrainTile() == Tile::TerrainTile_RockFull);
                if(coverageRoll < (fullRock ? 74 : 38)) {
                    const int variant = static_cast<int>((h >> 8) % static_cast<Uint32>(kNumRockVariants));
                    const Uint8 alpha = fullRock
                        ? static_cast<Uint8>(38u + ((h >> 20) % 42u))  // 38..79 on open rock plateaus
                        : static_cast<Uint8>(18u + ((h >> 20) % 20u)); // 18..37 near rock-sand coastlines
                    drawVariant(kRockSlotBase + variant, alpha, h, dest);
                }
            } else if(tile->getType() == Terrain_Mountain) {
                if(tile->getTerrainTile() == Tile::TerrainTile_MountainFull && coverageRoll < 60) {
                    const int variant = static_cast<int>((h >> 8) % static_cast<Uint32>(kNumRockVariants));
                    const Uint8 alpha = static_cast<Uint8>(30u + ((h >> 20) % 34u)); // 30..63
                    drawVariant(kRockSlotBase + variant, alpha, h, dest);
                }
            }
        }
    }
}
