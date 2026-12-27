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

#include <HighResLighting.h>

#include <Bullet.h>
#include <Definitions.h>
#include <Explosion.h>
#include <Game.h>
#include <House.h>
#include <Map.h>
#include <ObjectBase.h>
#include <ObjectManager.h>
#include <ScreenBorder.h>
#include <Tile.h>
#include <data.h>
#include <globals.h>
#include <mmath.h>
#include <structures/StructureBase.h>
#include <structures/ZoneStructure.h>
#include <units/UnitBase.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace {

constexpr int kShadowBoxSize = 64;
constexpr int kShadowBoxBorder = 14;
constexpr int kRadialTexSize = 64;
constexpr int kConeTexSize = 64;
constexpr int kAtlasGutter = 2;
constexpr int kAtlasW = kAtlasGutter + 64 + kAtlasGutter + 64 + kAtlasGutter; // 134
constexpr int kAtlasH = kAtlasGutter + 64 + kAtlasGutter;                     // 68
constexpr SDL_Rect kShadowBoxRect{ kAtlasGutter, kAtlasGutter, kShadowBoxSize, kShadowBoxSize };
constexpr SDL_Rect kShadowEllipseRect{ kAtlasGutter + 64 + kAtlasGutter, kAtlasGutter, kRadialTexSize, kRadialTexSize };
constexpr SDL_Rect kRadialGlowRect{ kAtlasGutter, kAtlasGutter, kRadialTexSize, kRadialTexSize };
constexpr SDL_Rect kHeadlightConeRect{ kAtlasGutter + 64 + kAtlasGutter, kAtlasGutter, kConeTexSize, kConeTexSize };

constexpr Uint8 kShadowTintR = 18;
constexpr Uint8 kShadowTintG = 22;
constexpr Uint8 kShadowTintB = 42;

// Bright sunlit Arrakis ambient: keeps high-res terrain and bright metallic
// vehicles vivid and sunlit while giving dynamic lights clear headroom.
constexpr Uint8 kAmbientR = 246;
constexpr Uint8 kAmbientG = 242;
constexpr Uint8 kAmbientB = 236;

constexpr std::array<float, NUM_ANGLES> kDirCos = {
    1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f
};
constexpr std::array<float, NUM_ANGLES> kDirSin = {
    0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f, 1.0f, 0.70710678f
};

inline Uint32 packRGBA(Uint8 r, Uint8 g, Uint8 b, Uint8 a) noexcept {
    // SCREEN_FORMAT is SDL_PIXELFORMAT_ABGR8888 (R in lowest byte on little-endian)
    return static_cast<Uint32>(r)
         | (static_cast<Uint32>(g) << 8)
         | (static_cast<Uint32>(b) << 16)
         | (static_cast<Uint32>(a) << 24);
}

inline float smoothstep(float edge0, float edge1, float x) noexcept {
    if(edge1 <= edge0) return x < edge0 ? 0.0f : 1.0f;
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline Uint8 clampByte(float v) noexcept {
    return static_cast<Uint8>(std::clamp(v, 0.0f, 255.0f));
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

bool isTurretOrPost(int itemID) noexcept {
    switch(itemID) {
        case Structure_GunTurret:
        case Structure_RocketTurret:
        case Structure_Scoutpost:
        case Structure_Flamepost:
        case Structure_Chemipost:
        case Structure_Slowpost:
            return true;
        default:
            return false;
    }
}

bool isWindtrapStructure(int itemID) noexcept {
    switch(itemID) {
        case Structure_WindTrap:
        case Structure_AdvancedWindTrap:
        case Structure_AdvancedWindTrapMK2:
        case Structure_AdvancedWindTrapMK3:
            return true;
        default:
            return false;
    }
}

bool isIndustrialWorkLightStructure(int itemID) noexcept {
    switch(itemID) {
        case Structure_Refinery:
        case Structure_Worfinery:
        case Structure_Doublefinery:
        case Structure_ConstructionYard:
        case Structure_LightFactory:
        case Structure_HeavyFactory:
        case Structure_HighTechFactory:
        case Structure_RepairYard:
        case Structure_StarPort:
        case Structure_Airport:
        case Structure_LoveFactory:
        case Structure_ChaosFactory:
            return true;
        default:
            return false;
    }
}

bool isAccentStructure(int itemID) noexcept {
    switch(itemID) {
        case Structure_Palace:
        case Structure_TechCenter:
        case Structure_IX:
        case Structure_Radar:
        case Structure_ResearchLab:
        case Structure_Stadium:
        case Structure_PoliceStation:
            return true;
        default:
            return false;
    }
}

int getEffectiveZoneDensity(const StructureBase* pStructure, const Tile* originTile) noexcept {
    int density = originTile ? static_cast<int>(originTile->getCityZoneDensity()) : 0;
    if(pStructure && isZoneStructure(pStructure->getItemID())) {
        const auto* pZone = static_cast<const ZoneStructure*>(pStructure);
        if(density == 0 && pZone->getResidentialPopulation() > 0) {
            density = 1;
        }
    }
    return density;
}

float getStructureHeightFactor(const StructureBase* pStructure, const Tile* originTile) noexcept {
    const int itemID = pStructure->getItemID();
    if(itemID == Structure_Slab1 || itemID == Structure_Slab4
       || itemID == Structure_Road || itemID == Structure_Park) {
        return 0.0f;
    }

    if(isZoneStructure(itemID)) {
        const int density = getEffectiveZoneDensity(pStructure, originTile);
        if(density <= 0) return 0.0f;
        return 0.16f + 0.034f * static_cast<float>(std::min(density, 8));
    }

    switch(itemID) {
        case Structure_Wall:
        case Structure_PowerLine:
            return 0.14f;

        case Structure_GunTurret:
        case Structure_RocketTurret:
        case Structure_Scoutpost:
        case Structure_Flamepost:
        case Structure_Chemipost:
        case Structure_Slowpost:
        case Structure_Silo:
        case Structure_RepairYard:
            return 0.21f;

        case Structure_WindTrap:
            return 0.36f;

        case Structure_AdvancedWindTrap:
        case Structure_AdvancedWindTrapMK2:
        case Structure_AdvancedWindTrapMK3:
        case Structure_TechCenter:
        case Structure_StarPort:
        case Structure_Stadium:
            return 0.39f;

        case Structure_Palace:
        case Structure_NuclearPlant:
            return 0.43f;

        default:
            return 0.28f;
    }
}

bool isStructureExploredOnScreen(const StructureBase* pStructure,
                                 const ScreenBorder* screenborder,
                                 bool observing,
                                 int localTeam,
                                 bool debug) {
    if(!pStructure || !screenborder || !currentGameMap) return false;
    const Coord& loc = pStructure->getLocation();
    const Coord& size = pStructure->getStructureSize();
    for(int x = loc.x; x < loc.x + size.x; ++x) {
        for(int y = loc.y; y < loc.y + size.y; ++y) {
            if(!currentGameMap->tileExists(x, y)) continue;
            if(!screenborder->isTileInsideScreen(Coord(x, y))) continue;
            if(debug || observing || currentGameMap->getTile(x, y)->isExploredByTeam(localTeam)) {
                return true;
            }
        }
    }
    return false;
}

float getVehicleShadowScale(int itemID) noexcept {
    switch(itemID) {
        case Unit_Devastator:
        case Unit_Harvester:
        case Unit_RebelHarvester:
        case Unit_CapacityHarvester:
        case Unit_FastHarvester:
        case Unit_MCV:
        case Unit_SiegeTank:
        case Unit_EliteSiegeTank:
        case Unit_ChemicalSiegeTank:
            return 1.16f;

        case Unit_Tank:
        case Unit_SonicTank:
        case Unit_Launcher:
        case Unit_EliteLauncher:
        case Unit_Deviator:
        case Unit_FlameTank:
        case Unit_RangedTank:
        case Unit_SlowTank:
            return 1.0f;

        case Unit_Quad:
        case Unit_FlameQuad:
        case Unit_RaiderQuad:
        case Unit_Trike:
        case Unit_RaiderTrike:
        case Unit_RocketTrike:
        case Unit_SonicTrike:
            return 0.78f;

        default:
            return 0.90f;
    }
}

bool vehicleHasHeadlights(int itemID) noexcept {
    if(isInfantryUnit(itemID) || isFlyingUnit(itemID) || isSandwormUnit(itemID)) {
        return false;
    }
    return isUnit(itemID);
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

void HighResLighting::reset() {
    lightmapTex_.reset();
    lightmapW_ = 0;
    lightmapH_ = 0;
    frameCounter_ = 0;
    seenObjectIDs_.clear();
    trackedExplosions_.clear();
    bloomQueue_.clear();
    bulletScratch_.clear();
    explosionScratch_.clear();
}

bool HighResLighting::ensureTextures(SDL_Renderer* renderer) {
    if(!renderer) return false;
    if(cachedRenderer_ != renderer) {
        shadowAtlasTex_.reset();
        lightAtlasTex_.reset();
        lightmapTex_.reset();
        lightmapW_ = 0;
        lightmapH_ = 0;
        cachedRenderer_ = renderer;
    }

    if(shadowAtlasTex_ && lightAtlasTex_) {
        return true;
    }

    // 1. Packed shadow atlas: left cell = feathered rounded-box (9-slice), right cell = radial ellipse
    {
        std::vector<Uint32> px(kAtlasW * kAtlasH, 0);
        const float halfBox = 0.5f * static_cast<float>(kShadowBoxSize);
        const float innerHalf = halfBox - static_cast<float>(kShadowBoxBorder);
        const float feather = static_cast<float>(kShadowBoxBorder);
        for(int y = 0; y < kShadowBoxSize; ++y) {
            const float dy = std::max(0.0f, std::fabs((static_cast<float>(y) + 0.5f) - halfBox) - innerHalf);
            for(int x = 0; x < kShadowBoxSize; ++x) {
                const float dx = std::max(0.0f, std::fabs((static_cast<float>(x) + 0.5f) - halfBox) - innerHalf);
                const float dist = std::sqrt(dx * dx + dy * dy);
                const float alpha = 1.0f - smoothstep(0.0f, feather, dist);
                px[(kShadowBoxRect.y + y) * kAtlasW + (kShadowBoxRect.x + x)] =
                    packRGBA(255, 255, 255, clampByte(alpha * 255.0f));
            }
        }
        const float halfEll = 0.5f * static_cast<float>(kRadialTexSize);
        for(int y = 0; y < kRadialTexSize; ++y) {
            const float ny = ((static_cast<float>(y) + 0.5f) - halfEll) / halfEll;
            for(int x = 0; x < kRadialTexSize; ++x) {
                const float nx = ((static_cast<float>(x) + 0.5f) - halfEll) / halfEll;
                const float r2 = nx * nx + ny * ny;
                float alpha = 0.0f;
                if(r2 < 1.0f) {
                    const float fall = 1.0f - r2;
                    alpha = fall * fall;
                }
                px[(kShadowEllipseRect.y + y) * kAtlasW + (kShadowEllipseRect.x + x)] =
                    packRGBA(255, 255, 255, clampByte(alpha * 255.0f));
            }
        }
        shadowAtlasTex_ = createStaticRGBA(renderer, kAtlasW, kAtlasH, px, SDL_BLENDMODE_BLEND);
    }

    // 2. Packed additive light atlas: left cell = soft radial glow, right cell = directional headlight cone
    {
        std::vector<Uint32> px(kAtlasW * kAtlasH, packRGBA(0, 0, 0, 255));
        const float halfRad = 0.5f * static_cast<float>(kRadialTexSize);
        for(int y = 0; y < kRadialTexSize; ++y) {
            const float ny = ((static_cast<float>(y) + 0.5f) - halfRad) / halfRad;
            for(int x = 0; x < kRadialTexSize; ++x) {
                const float nx = ((static_cast<float>(x) + 0.5f) - halfRad) / halfRad;
                const float r = std::sqrt(nx * nx + ny * ny);
                float v = 0.0f;
                if(r < 1.0f) {
                    const float t = 1.0f - r;
                    v = 0.65f * (t * t) + 0.35f * (t * t * t * t);
                }
                const Uint8 c = clampByte(v * 255.0f);
                px[(kRadialGlowRect.y + y) * kAtlasW + (kRadialGlowRect.x + x)] = packRGBA(c, c, c, 255);
            }
        }
        constexpr float originX = 6.0f;
        constexpr float originY = 0.5f * static_cast<float>(kConeTexSize);
        constexpr float maxLen = static_cast<float>(kConeTexSize) - originX - 2.0f;
        constexpr float halfAngleRad = 0.44f;
        for(int y = 0; y < kConeTexSize; ++y) {
            const float dy = (static_cast<float>(y) + 0.5f) - originY;
            for(int x = 0; x < kConeTexSize; ++x) {
                const float dx = (static_cast<float>(x) + 0.5f) - originX;
                float intensity = 0.0f;
                if(dx > 0.0f) {
                    const float dist = std::sqrt(dx * dx + dy * dy);
                    const float u = dist / maxLen;
                    if(u < 1.0f) {
                        const float ang = std::fabs(std::atan2(dy, dx));
                        const float angMask = 1.0f - smoothstep(halfAngleRad * 0.25f, halfAngleRad, ang);
                        const float startFade = smoothstep(0.0f, 0.08f, u);
                        const float distFalloff = (1.0f - u) * (1.0f - u);
                        intensity = angMask * startFade * distFalloff;
                    }
                }
                const float coreDist = std::sqrt((dx - 2.0f) * (dx - 2.0f) + dy * dy) / 7.5f;
                if(coreDist < 1.0f) {
                    const float core = (1.0f - coreDist) * (1.0f - coreDist) * 0.65f;
                    intensity = std::max(intensity, core);
                }
                const Uint8 c = clampByte(intensity * 255.0f);
                px[(kHeadlightConeRect.y + y) * kAtlasW + (kHeadlightConeRect.x + x)] = packRGBA(c, c, c, 255);
            }
        }
        lightAtlasTex_ = createStaticRGBA(renderer, kAtlasW, kAtlasH, px, SDL_BLENDMODE_ADD);
    }

    return shadowAtlasTex_ && lightAtlasTex_;
}

bool HighResLighting::ensureLightmap(SDL_Renderer* renderer, int width, int height) {
    const int targetW = std::max(1, (width + 3) / 4);
    const int targetH = std::max(1, (height + 3) / 4);
    if(lightmapTex_ && lightmapW_ == targetW && lightmapH_ == targetH) {
        return true;
    }

    sdl2::texture_ptr tex{SDL_CreateTexture(renderer,
                                            SCREEN_FORMAT,
                                            SDL_TEXTUREACCESS_TARGET,
                                            targetW, targetH)};
    if(!tex) {
        return false;
    }
    SDL_SetTextureBlendMode(tex.get(), SDL_BLENDMODE_MOD);
    SDL_SetTextureScaleMode(tex.get(), SDL_ScaleModeLinear);
    lightmapTex_ = std::move(tex);
    lightmapW_ = targetW;
    lightmapH_ = targetH;
    return true;
}

void HighResLighting::drawNineSliceShadow(SDL_Renderer* renderer, const SDL_Rect& dest, Uint8 alpha) const {
    if(!shadowAtlasTex_ || dest.w <= 0 || dest.h <= 0 || alpha == 0) return;

    SDL_SetTextureColorMod(shadowAtlasTex_.get(), kShadowTintR, kShadowTintG, kShadowTintB);
    SDL_SetTextureAlphaMod(shadowAtlasTex_.get(), alpha);

    // Clamp destination border size so tiny zoomed-out buildings don't invert the center slice
    const int dstBorder = std::min({kShadowBoxBorder, dest.w / 2, dest.h / 2});
    if(dstBorder <= 1 || dest.w <= 2 * dstBorder || dest.h <= 2 * dstBorder) {
        SDL_RenderCopy(renderer, shadowAtlasTex_.get(), &kShadowBoxRect, &dest);
        return;
    }

    const int srcB = kShadowBoxBorder;
    const int srcMid = kShadowBoxSize - 2 * srcB;
    const int dstMidW = dest.w - 2 * dstBorder;
    const int dstMidH = dest.h - 2 * dstBorder;

    const int sx[3] = {kShadowBoxRect.x, kShadowBoxRect.x + srcB, kShadowBoxRect.x + srcB + srcMid};
    const int sy[3] = {kShadowBoxRect.y, kShadowBoxRect.y + srcB, kShadowBoxRect.y + srcB + srcMid};
    const int sw[3] = {srcB, srcMid, srcB};
    const int dx[3] = {dest.x, dest.x + dstBorder, dest.x + dstBorder + dstMidW};
    const int dw[3] = {dstBorder, dstMidW, dstBorder};

    const int dy[3] = {dest.y, dest.y + dstBorder, dest.y + dstBorder + dstMidH};
    const int dh[3] = {dstBorder, dstMidH, dstBorder};

    for(int row = 0; row < 3; ++row) {
        if(dh[row] <= 0) continue;
        for(int col = 0; col < 3; ++col) {
            if(dw[col] <= 0) continue;
            SDL_Rect src{sx[col], sy[row], sw[col], sw[row]};
            SDL_Rect dst{dx[col], dy[row], dw[col], dh[row]};
            SDL_RenderCopy(renderer, shadowAtlasTex_.get(), &src, &dst);
        }
    }
}

void HighResLighting::drawStructureShadows(SDL_Renderer* renderer,
                                           const ScreenBorder* screenborder,
                                           const std::vector<Tile*>& structureTiles,
                                           bool observing,
                                           int localTeam,
                                           bool debug) {
    if(!renderer || !screenborder || structureTiles.empty()) return;
    if(!ensureTextures(renderer)) return;

    const SDL_Rect drawRect = screenborder->getDrawingRect();
    ScopedClipRect clip(renderer, drawRect, !screenborder->drawsOffscreen());

    seenObjectIDs_.clear();
    const float tilePx = static_cast<float>(std::max(1, screenborder->world2screenX(TILESIZE) - screenborder->world2screenX(0)));

    for(const Tile* pTile : structureTiles) {
        if(!pTile || !pTile->hasANonInfantryGroundObject()) continue;
        const ObjectBase* pObj = pTile->getNonInfantryGroundObject();
        if(!pObj || !pObj->isAStructure()) continue;

        const Uint32 objID = pObj->getObjectID();
        if(!seenObjectIDs_.insert(objID).second) continue;

        const auto* pStructure = static_cast<const StructureBase*>(pObj);
        if(!isStructureExploredOnScreen(pStructure, screenborder, observing, localTeam, debug)) {
            continue;
        }

        const Coord& loc = pStructure->getLocation();
        const Tile* originTile = (currentGameMap && currentGameMap->tileExists(loc))
            ? currentGameMap->getTile(loc) : pTile;

        const float heightFactor = getStructureHeightFactor(pStructure, originTile);
        if(heightFactor <= 0.0f) continue;

        const Coord& size = pStructure->getStructureSize();
        const int left = screenborder->world2screenX(loc.x * TILESIZE);
        const int top = screenborder->world2screenY(loc.y * TILESIZE);
        const int right = screenborder->world2screenX((loc.x + size.x) * TILESIZE);
        const int bottom = screenborder->world2screenY((loc.y + size.y) * TILESIZE);
        const int width = right - left;
        const int height = bottom - top;
        if(width <= 0 || height <= 0) continue;

        const int shiftX = std::max(2, static_cast<int>(std::lround(tilePx * heightFactor * 0.92f)));
        const int shiftY = std::max(2, static_cast<int>(std::lround(tilePx * heightFactor * 0.72f)));

        if(isTurretOrPost(pStructure->getItemID())) {
            SDL_SetTextureColorMod(shadowAtlasTex_.get(), kShadowTintR, kShadowTintG, kShadowTintB);
            SDL_SetTextureAlphaMod(shadowAtlasTex_.get(), 118);
            const int pad = std::max(2, static_cast<int>(std::lround(tilePx * 0.08f)));
            SDL_Rect dst{
                left + shiftX - pad,
                top + shiftY - pad,
                width + 2 * pad,
                height + 2 * pad
            };
            SDL_RenderCopy(renderer, shadowAtlasTex_.get(), &kShadowEllipseRect, &dst);
        } else {
            // Subtle contact AO halo around the building base to seat it on the terrain
            const int aoPad = std::max(2, static_cast<int>(std::lround(tilePx * 0.08f)));
            SDL_Rect aoRect{
                left - aoPad,
                top - aoPad,
                width + 2 * aoPad,
                height + 2 * aoPad
            };
            drawNineSliceShadow(renderer, aoRect, 48);

            // Directional down-right cast shadow scaled by structure height class
            const int featherPad = std::max(3, static_cast<int>(std::lround(tilePx * 0.14f)));
            SDL_Rect castRect{
                left + shiftX - featherPad / 2,
                top + shiftY - featherPad / 2,
                width + featherPad,
                height + featherPad
            };
            drawNineSliceShadow(renderer, castRect, 114);
        }
    }
}

void HighResLighting::drawGroundUnitShadows(SDL_Renderer* renderer,
                                            const ScreenBorder* screenborder,
                                            const std::vector<Tile*>& infantryTiles,
                                            const std::vector<Tile*>& nonInfantryTiles,
                                            bool observing,
                                            int localTeam,
                                            bool debug) {
    if(!renderer || !screenborder || !currentGame) return;
    if(infantryTiles.empty() && nonInfantryTiles.empty()) return;
    if(!ensureTextures(renderer)) return;

    const SDL_Rect drawRect = screenborder->getDrawingRect();
    ScopedClipRect clip(renderer, drawRect, !screenborder->drawsOffscreen());

    const float tilePx = static_cast<float>(std::max(1, screenborder->world2screenX(TILESIZE) - screenborder->world2screenX(0)));
    const ObjectManager& objMgr = currentGame->getObjectManager();

    SDL_SetTextureColorMod(shadowAtlasTex_.get(), kShadowTintR, kShadowTintG, kShadowTintB);

    // Infantry small contact shadows
    if(!infantryTiles.empty()) {
        SDL_SetTextureAlphaMod(shadowAtlasTex_.get(), 102);
        const int rx = std::max(3, static_cast<int>(std::lround(tilePx * 0.14f)));
        const int ry = std::max(2, static_cast<int>(std::lround(tilePx * 0.10f)));
        const int offX = std::max(1, static_cast<int>(std::lround(tilePx * 0.03f)));
        const int offY = std::max(1, static_cast<int>(std::lround(tilePx * 0.07f)));

        for(const Tile* pTile : infantryTiles) {
            if(!pTile) continue;
            if(!debug && !observing && pTile->isFoggedByTeam(localTeam)) continue;

            for(Uint32 objectID : pTile->getInfantryList()) {
                const ObjectBase* pObj = objMgr.getObject(objectID);
                if(!pObj || !pObj->isAUnit()) continue;
                if(!debug && !observing && !pObj->isVisible(localTeam)) continue;
                if(pTile->getLocation() != pObj->getLocation()) continue;

                const int sx = screenborder->world2screenX(pObj->getRealX()) + offX;
                const int sy = screenborder->world2screenY(pObj->getRealY()) + offY;
                SDL_Rect dst{sx - rx, sy - ry, rx * 2, ry * 2};
                SDL_RenderCopy(renderer, shadowAtlasTex_.get(), &kShadowEllipseRect, &dst);
            }
        }
    }

    // Ground vehicle contact shadows
    if(!nonInfantryTiles.empty()) {
        for(const Tile* pTile : nonInfantryTiles) {
            if(!pTile) continue;
            if(!debug && !observing && pTile->isFoggedByTeam(localTeam)) continue;

            for(Uint32 objectID : pTile->getNonInfantryGroundObjectList()) {
                const ObjectBase* pObj = objMgr.getObject(objectID);
                if(!pObj || !pObj->isAUnit() || !pObj->isAGroundUnit() || pObj->isInfantry()) continue;
                if(isSandwormUnit(pObj->getItemID())) continue;
                if(!debug && !observing && !pObj->isVisible(localTeam)) continue;
                if(pTile->getLocation() != pObj->getLocation()) continue;

                const float scale = getVehicleShadowScale(pObj->getItemID());
                const int rx = std::max(5, static_cast<int>(std::lround(tilePx * 0.40f * scale)));
                const int ry = std::max(4, static_cast<int>(std::lround(tilePx * 0.31f * scale)));
                const int offX = std::max(2, static_cast<int>(std::lround(tilePx * 0.08f * scale)));
                const int offY = std::max(2, static_cast<int>(std::lround(tilePx * 0.11f * scale)));

                const int sx = screenborder->world2screenX(pObj->getRealX()) + offX;
                const int sy = screenborder->world2screenY(pObj->getRealY()) + offY;

                SDL_SetTextureAlphaMod(shadowAtlasTex_.get(), scale > 1.05f ? 128 : 118);
                SDL_Rect dst{sx - rx, sy - ry, rx * 2, ry * 2};
                SDL_RenderCopy(renderer, shadowAtlasTex_.get(), &kShadowEllipseRect, &dst);
            }
        }
    }
}

void HighResLighting::drawRadialLightOnLightmap(SDL_Renderer* renderer,
                                                float boardX, float boardY,
                                                float boardRadius,
                                                const SDL_Rect& drawRect,
                                                float scaleX, float scaleY,
                                                Uint8 r, Uint8 g, Uint8 b, Uint8 a) const {
    if(boardRadius <= 1.0f || a == 0 || !lightAtlasTex_) return;
    const float lx = (boardX - static_cast<float>(drawRect.x)) * scaleX;
    const float ly = (boardY - static_cast<float>(drawRect.y)) * scaleY;
    const float rx = boardRadius * scaleX;
    const float ry = boardRadius * scaleY;

    if(lx + rx < 0.0f || lx - rx > static_cast<float>(lightmapW_)
       || ly + ry < 0.0f || ly - ry > static_cast<float>(lightmapH_)) {
        return;
    }

    SDL_SetTextureColorMod(lightAtlasTex_.get(), r, g, b);
    SDL_SetTextureAlphaMod(lightAtlasTex_.get(), a);
    SDL_Rect dst{
        static_cast<int>(std::lround(lx - rx)),
        static_cast<int>(std::lround(ly - ry)),
        std::max(2, static_cast<int>(std::lround(rx * 2.0f))),
        std::max(2, static_cast<int>(std::lround(ry * 2.0f)))
    };
    SDL_RenderCopy(renderer, lightAtlasTex_.get(), &kRadialGlowRect, &dst);
}

void HighResLighting::drawHeadlightConeOnLightmap(SDL_Renderer* renderer,
                                                  float boardX, float boardY,
                                                  float lengthPx, float widthPx,
                                                  int drawnAngle,
                                                  const SDL_Rect& drawRect,
                                                  float scaleX, float scaleY,
                                                  Uint8 r, Uint8 g, Uint8 b, Uint8 a) const {
    if(lengthPx <= 2.0f || widthPx <= 2.0f || a == 0 || !lightAtlasTex_) return;
    const int dir = drawnAngle & 7;
    const float lx = (boardX - static_cast<float>(drawRect.x)) * scaleX;
    const float ly = (boardY - static_cast<float>(drawRect.y)) * scaleY;
    const float w = std::max(4.0f, lengthPx * scaleX);
    const float h = std::max(4.0f, widthPx * scaleY);

    const float pad = std::max(w, h);
    if(lx + pad < 0.0f || lx - pad > static_cast<float>(lightmapW_)
       || ly + pad < 0.0f || ly - pad > static_cast<float>(lightmapH_)) {
        return;
    }

    const int pivotX = std::max(1, static_cast<int>(std::lround(w * (6.0f / static_cast<float>(kConeTexSize)))));
    const int pivotY = static_cast<int>(std::lround(h * 0.5f));
    SDL_Rect dst{
        static_cast<int>(std::lround(lx)) - pivotX,
        static_cast<int>(std::lround(ly)) - pivotY,
        static_cast<int>(std::lround(w)),
        static_cast<int>(std::lround(h))
    };
    SDL_Point center{pivotX, pivotY};
    const double angleDeg = static_cast<double>((8 - dir) & 7) * 45.0;

    SDL_SetTextureColorMod(lightAtlasTex_.get(), r, g, b);
    SDL_SetTextureAlphaMod(lightAtlasTex_.get(), a);
    SDL_RenderCopyEx(renderer, lightAtlasTex_.get(), &kHeadlightConeRect, &dst, angleDeg, &center, SDL_FLIP_NONE);
}

void HighResLighting::drawLightingPass(SDL_Renderer* renderer,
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
                                       bool debug) {
    bulletScratch_.clear();
    bulletScratch_.reserve(bullets.size());
    for(const Bullet* b : bullets) {
        if(b) bulletScratch_.push_back(b);
    }
    explosionScratch_.clear();
    explosionScratch_.reserve(explosions.size());
    for(const Explosion* e : explosions) {
        if(e) explosionScratch_.push_back(e);
    }
    drawLightingPassImpl(renderer, screenborder, map, x1, y1, x2, y2,
                         nonInfantryTiles, bulletScratch_, explosionScratch_,
                         citySimActive, gameCycleCount, observing, localTeam, debug);
}

void HighResLighting::drawLightingPass(SDL_Renderer* renderer,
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
                                       bool debug) {
    bulletScratch_.clear();
    for(const Bullet* b : bullets) {
        if(b) bulletScratch_.push_back(b);
    }
    explosionScratch_.clear();
    for(const Explosion* e : explosions) {
        if(e) explosionScratch_.push_back(e);
    }
    drawLightingPassImpl(renderer, screenborder, map, x1, y1, x2, y2,
                         nonInfantryTiles, bulletScratch_, explosionScratch_,
                         citySimActive, gameCycleCount, observing, localTeam, debug);
}

void HighResLighting::drawLightingPassImpl(SDL_Renderer* renderer,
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
                                           bool debug) {
    if(!renderer || !screenborder || !map) return;
    if(!ensureTextures(renderer)) return;

    const SDL_Rect drawRect = screenborder->getDrawingRect();
    if(drawRect.w <= 0 || drawRect.h <= 0) return;
    if(!ensureLightmap(renderer, drawRect.w, drawRect.h)) return;

    ++frameCounter_;
    const Uint32 nowMs = SDL_GetTicks();
    const float tilePx = static_cast<float>(std::max(1, screenborder->world2screenX(TILESIZE) - screenborder->world2screenX(0)));
    const float scaleX = static_cast<float>(lightmapW_) / static_cast<float>(drawRect.w);
    const float scaleY = static_cast<float>(lightmapH_) / static_cast<float>(drawRect.h);

    bloomQueue_.clear();

    // CRITICAL: preserve active render target AND HiDPI scale (may be Retina zoomBoardTexture!)
    SDL_Texture* const prevTarget = SDL_GetRenderTarget(renderer);
    float prevScaleX = 1.0f;
    float prevScaleY = 1.0f;
    SDL_RenderGetScale(renderer, &prevScaleX, &prevScaleY);
    if(SDL_SetRenderTarget(renderer, lightmapTex_.get()) != 0) {
        return;
    }
    SDL_RenderSetScale(renderer, 1.0f, 1.0f);

    // Fill lightmap with warm sunlit Arrakis daylight ambient
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(renderer, kAmbientR, kAmbientG, kAmbientB, 255);
    SDL_RenderClear(renderer);

    // ------------------------------------------------------------------
    // 1. DuneCity Roads & Street-Lamp Pools
    // ------------------------------------------------------------------
    if(citySimActive) {
        const int clampedX1 = std::max(0, x1);
        const int clampedY1 = std::max(0, y1);
        const int clampedX2 = std::min(static_cast<int>(map->getSizeX()), x2);
        const int clampedY2 = std::min(static_cast<int>(map->getSizeY()), y2);

        for(int tx = clampedX1; tx < clampedX2; ++tx) {
            for(int ty = clampedY1; ty < clampedY2; ++ty) {
                if(((tx + ty) & 1) != 0) continue; // Every 2nd tile avoids washout
                const Tile* pTile = map->getTile(tx, ty);
                if(!pTile || !pTile->isRoad()) continue;
                if(!debug && !observing && !pTile->isExploredByTeam(localTeam)) continue;

                const float sx = static_cast<float>(screenborder->world2screenX(tx * TILESIZE + TILESIZE / 2));
                const float sy = static_cast<float>(screenborder->world2screenY(ty * TILESIZE + TILESIZE / 2));
                drawRadialLightOnLightmap(renderer, sx, sy, tilePx * 1.25f,
                                          drawRect, scaleX, scaleY,
                                          255, 206, 128, 56);
                bloomQueue_.push_back({sx, sy, tilePx * 0.28f, 255, 224, 150, 22});
            }
        }
    }

    // ------------------------------------------------------------------
    // 2. Buildings (Windtraps, Work Lights, Accents, Zones, Firelight)
    //    and Ground Vehicles (Directional Headlight Cones)
    // ------------------------------------------------------------------
    seenObjectIDs_.clear();
    const ObjectManager* objMgr = currentGame ? &currentGame->getObjectManager() : nullptr;
    const float timeSec = static_cast<float>(nowMs) * 0.001f;

    for(const Tile* pTile : nonInfantryTiles) {
        if(!pTile) continue;

        // Structures on this tile (deduplicated)
        if(pTile->hasANonInfantryGroundObject()) {
            const ObjectBase* pObj = pTile->getNonInfantryGroundObject();
            if(pObj && pObj->isAStructure() && seenObjectIDs_.insert(pObj->getObjectID()).second) {
                const auto* pStructure = static_cast<const StructureBase*>(pObj);
                if(isStructureExploredOnScreen(pStructure, screenborder, observing, localTeam, debug)) {
                    const int itemID = pStructure->getItemID();
                    const Coord& loc = pStructure->getLocation();
                    const Coord& size = pStructure->getStructureSize();
                    const float cx = static_cast<float>(screenborder->world2screenX(loc.x * TILESIZE + (size.x * TILESIZE) / 2));
                    const float cy = static_cast<float>(screenborder->world2screenY(loc.y * TILESIZE + (size.y * TILESIZE) / 2));
                    const float footSpan = 0.5f * static_cast<float>(size.x + size.y);

                    if(isWindtrapStructure(itemID)) {
                        const float pulse = 0.88f + 0.12f * std::sin(timeSec * 3.1f + static_cast<float>(pObj->getObjectID() & 31));
                        drawRadialLightOnLightmap(renderer, cx, cy, tilePx * (1.5f + 0.45f * footSpan),
                                                  drawRect, scaleX, scaleY,
                                                  72, 208, 255, clampByte(96.0f * pulse));
                        bloomQueue_.push_back({cx, cy, tilePx * (0.65f + 0.15f * footSpan),
                                               85, 225, 255, clampByte(52.0f * pulse)});
                    } else if(itemID == Structure_NuclearPlant) {
                        const float pulse = 0.90f + 0.10f * std::sin(timeSec * 2.4f + static_cast<float>(pObj->getObjectID() & 31));
                        drawRadialLightOnLightmap(renderer, cx, cy, tilePx * 2.9f,
                                                  drawRect, scaleX, scaleY,
                                                  95, 238, 215, clampByte(100.0f * pulse));
                        bloomQueue_.push_back({cx, cy, tilePx * 1.0f,
                                               105, 245, 225, clampByte(50.0f * pulse)});
                    } else if(isIndustrialWorkLightStructure(itemID)) {
                        drawRadialLightOnLightmap(renderer, cx, cy, tilePx * (1.45f + 0.40f * footSpan),
                                                  drawRect, scaleX, scaleY,
                                                  255, 190, 98, 72);
                        bloomQueue_.push_back({cx, cy, tilePx * 0.65f, 255, 200, 115, 24});
                    } else if(isAccentStructure(itemID)) {
                        Uint8 ar = 235, ag = 205, ab = 155;
                        if(const House* owner = pStructure->getOwner()) {
                            const SDL_Color hc = getHouseColorSDL(getHouseVisualHouse(owner->getHouseID()), 3);
                            ar = static_cast<Uint8>((static_cast<int>(hc.r) + 255) / 2);
                            ag = static_cast<Uint8>((static_cast<int>(hc.g) + 245) / 2);
                            ab = static_cast<Uint8>((static_cast<int>(hc.b) + 230) / 2);
                        }
                        drawRadialLightOnLightmap(renderer, cx, cy, tilePx * (1.5f + 0.40f * footSpan),
                                                  drawRect, scaleX, scaleY,
                                                  ar, ag, ab, 68);
                        bloomQueue_.push_back({cx, cy, tilePx * 0.70f, ar, ag, ab, 24});
                    } else if(isZoneStructure(itemID)) {
                        const Tile* originTile = map->tileExists(loc) ? map->getTile(loc) : pTile;
                        const int density = getEffectiveZoneDensity(pStructure, originTile);
                        if(density > 0) {
                            const float radius = tilePx * (1.55f + 0.14f * static_cast<float>(std::min(density, 8)));
                            const Uint8 alpha = clampByte(42.0f + 5.0f * static_cast<float>(std::min(density, 8)));
                            drawRadialLightOnLightmap(renderer, cx, cy, radius,
                                                      drawRect, scaleX, scaleY,
                                                      255, 208, 126, alpha);
                        }
                    }

                    // Burning / heavily damaged building flickering firelight
                    const int maxHP = pStructure->getMaxHealth();
                    if(maxHP > 0 && pStructure->getHealth().toFloat() < static_cast<float>(maxHP) * 0.5f) {
                        const float phase = static_cast<float>(pStructure->getObjectID() * 17u & 255u) * 0.13f;
                        const float flicker = 0.76f
                            + 0.16f * std::sin(timeSec * 13.7f + phase)
                            + 0.08f * std::sin(timeSec * 23.3f + phase * 1.7f);
                        const float dmgSeverity = std::clamp(
                            1.0f - (pStructure->getHealth().toFloat() / (static_cast<float>(maxHP) * 0.5f)),
                            0.25f, 1.0f);
                        const float fIntensity = flicker * (0.65f + 0.35f * dmgSeverity);
                        drawRadialLightOnLightmap(renderer, cx, cy, tilePx * (1.8f + 0.35f * footSpan),
                                                  drawRect, scaleX, scaleY,
                                                  255, 122, 34, clampByte(112.0f * fIntensity));
                        bloomQueue_.push_back({cx, cy, tilePx * (0.85f + 0.20f * footSpan),
                                               255, 136, 42, clampByte(66.0f * fIntensity)});
                    }
                }
            }
        }

        // Ground vehicle directional headlights
        if(objMgr && (debug || observing || !pTile->isFoggedByTeam(localTeam))) {
            for(Uint32 objectID : pTile->getNonInfantryGroundObjectList()) {
                const ObjectBase* pObj = objMgr->getObject(objectID);
                if(!pObj || !pObj->isAUnit() || !pObj->isAGroundUnit()) continue;
                if(!vehicleHasHeadlights(pObj->getItemID())) continue;
                if(!debug && !observing && !pObj->isVisible(localTeam)) continue;
                if(pTile->getLocation() != pObj->getLocation()) continue;

                const auto* pUnit = static_cast<const UnitBase*>(pObj);
                const int dir = pUnit->getAngle() & 7;
                const float scale = getVehicleShadowScale(pUnit->getItemID());
                const float ux = static_cast<float>(screenborder->world2screenX(pUnit->getRealX()));
                const float uy = static_cast<float>(screenborder->world2screenY(pUnit->getRealY()));
                const float noseOff = tilePx * 0.20f * scale;
                const float hx = ux + kDirCos[dir] * noseOff;
                const float hy = uy + kDirSin[dir] * noseOff;

                drawHeadlightConeOnLightmap(renderer, hx, hy,
                                            tilePx * (1.75f * scale),
                                            tilePx * (1.20f * scale),
                                            dir, drawRect, scaleX, scaleY,
                                            255, 232, 178, 86);
                bloomQueue_.push_back({hx, hy, tilePx * 0.24f * scale, 255, 238, 190, 26});
            }
        }
    }

    // ------------------------------------------------------------------
    // 3. Projectiles / Bullets
    // ------------------------------------------------------------------
    for(const Bullet* pBullet : bullets) {
        if(!pBullet) continue;
        const float wx = pBullet->getRealX().toFloat();
        const float wy = pBullet->getRealY().toFloat();
        const int tx = static_cast<int>(wx) / TILESIZE;
        const int ty = static_cast<int>(wy) / TILESIZE;
        if(!debug && !observing) {
            if(!map->tileExists(tx, ty)) continue;
            const Tile* pTile = map->getTile(tx, ty);
            if(!pTile->isExploredByTeam(localTeam) || pTile->isFoggedByTeam(localTeam)) continue;
        }

        const float sx = static_cast<float>(screenborder->world2screenX(wx));
        const float sy = static_cast<float>(screenborder->world2screenY(wy));

        Uint8 r = 255, g = 180, b = 80;
        float lightRadiusTiles = 1.1f;
        Uint8 lightAlpha = 95;
        float bloomRadiusTiles = 0.55f;
        Uint8 bloomAlpha = 55;

        switch(pBullet->getBulletID()) {
            case Bullet_LargeRocket:
            case Bullet_Napalm:
                r = 255; g = 152; b = 50;
                lightRadiusTiles = 2.7f;
                lightAlpha = 185;
                bloomRadiusTiles = 1.25f;
                bloomAlpha = 115;
                break;

            case Bullet_Rocket:
            case Bullet_TurretRocket:
            case Bullet_Flame:
            case Bullet_Bomb:
                r = 255; g = 156; b = 52;
                lightRadiusTiles = 1.65f;
                lightAlpha = 145;
                bloomRadiusTiles = 0.80f;
                bloomAlpha = 84;
                break;

            case Bullet_SmallRocket:
                r = 255; g = 172; b = 72;
                lightRadiusTiles = 1.20f;
                lightAlpha = 115;
                bloomRadiusTiles = 0.60f;
                bloomAlpha = 64;
                break;

            case Bullet_Sonic:
            case Bullet_SonicTrike:
                r = 72; g = 228; b = 255;
                lightRadiusTiles = 1.95f;
                lightAlpha = 165;
                bloomRadiusTiles = 1.05f;
                bloomAlpha = 104;
                break;

            case Bullet_DRocket:
                r = 65; g = 238; b = 96;
                lightRadiusTiles = 1.75f;
                lightAlpha = 150;
                bloomRadiusTiles = 0.85f;
                bloomAlpha = 88;
                break;

            case Bullet_Heal:
                r = 85; g = 238; b = 186;
                lightRadiusTiles = 1.45f;
                lightAlpha = 125;
                bloomRadiusTiles = 0.72f;
                bloomAlpha = 70;
                break;

            case Bullet_Slow:
                r = 132; g = 152; b = 255;
                lightRadiusTiles = 1.45f;
                lightAlpha = 125;
                bloomRadiusTiles = 0.72f;
                bloomAlpha = 72;
                break;

            case Bullet_ShellLarge:
            case Bullet_ShellTurret:
                r = 255; g = 204; b = 112;
                lightRadiusTiles = 1.10f;
                lightAlpha = 105;
                bloomRadiusTiles = 0.52f;
                bloomAlpha = 54;
                break;

            case Bullet_ShellMedium:
            case Bullet_ShellSmall:
            default:
                r = 255; g = 216; b = 134;
                lightRadiusTiles = 0.85f;
                lightAlpha = 85;
                bloomRadiusTiles = 0.42f;
                bloomAlpha = 44;
                break;
        }

        drawRadialLightOnLightmap(renderer, sx, sy, tilePx * lightRadiusTiles,
                                  drawRect, scaleX, scaleY, r, g, b, lightAlpha);
        bloomQueue_.push_back({sx, sy, tilePx * bloomRadiusTiles, r, g, b, bloomAlpha});
    }

    // ------------------------------------------------------------------
    // 4. Explosions (Age-tracked intense flash -> warm blast -> firelight)
    // ------------------------------------------------------------------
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
            trackedExplosions_[key] = TrackedExplosion{pos, nowMs, frameCounter_};
            it = trackedExplosions_.find(key);
        } else {
            it->second.lastSeenFrame = frameCounter_;
        }

        const Uint32 ageMs = nowMs - it->second.firstSeenMs;
        const bool majorSite = pTile && (pTile->getDestroyedStructureTile() != DestroyedStructure_None || pTile->hasAStructure());
        const float baseRadiusTiles = majorSite ? 3.9f : 2.85f;

        const float sx = static_cast<float>(screenborder->world2screenX(pos.x));
        const float sy = static_cast<float>(screenborder->world2screenY(pos.y));

        if(ageMs < 520u) {
            // Fast initial flash peaking early, then smooth warm decay
            const float t = static_cast<float>(ageMs) / 520.0f;
            const float envelope = (t < 0.14f)
                ? (0.72f + 0.28f * (t / 0.14f))
                : std::pow(1.0f - (t - 0.14f) / 0.86f, 1.35f);
            const float radius = tilePx * baseRadiusTiles * (0.85f + 0.28f * std::min(1.0f, t * 2.5f));

            drawRadialLightOnLightmap(renderer, sx, sy, radius,
                                      drawRect, scaleX, scaleY,
                                      255, 198, 108, clampByte(240.0f * envelope));

            // Warm outer explosion bloom
            bloomQueue_.push_back({sx, sy, tilePx * (baseRadiusTiles * 0.56f),
                                   255, 166, 62, clampByte(132.0f * envelope)});

            // White-hot flash core during the opening 180ms
            if(ageMs < 180u) {
                const float coreEnv = 1.0f - static_cast<float>(ageMs) / 180.0f;
                bloomQueue_.push_back({sx, sy, tilePx * (baseRadiusTiles * 0.28f),
                                       255, 244, 205, clampByte(108.0f * coreEnv)});
            }
        } else {
            // Long-lived persistent ground flame (Explosion_Flames / FlameImpact): flickering firelight
            const float phase = static_cast<float>((key >> 4) & 255u) * 0.17f + static_cast<float>(gameCycleCount) * 0.02f;
            const float flicker = 0.78f + 0.22f * std::sin(timeSec * 15.5f + phase);
            drawRadialLightOnLightmap(renderer, sx, sy, tilePx * 2.25f,
                                      drawRect, scaleX, scaleY,
                                      255, 134, 42, clampByte(155.0f * flicker));
            bloomQueue_.push_back({sx, sy, tilePx * 0.95f,
                                   255, 132, 38, clampByte(66.0f * flicker)});
        }
    }

    // Prune expired explosion entries
    for(auto it = trackedExplosions_.begin(); it != trackedExplosions_.end(); ) {
        if(it->second.lastSeenFrame != frameCounter_) {
            it = trackedExplosions_.erase(it);
        } else {
            ++it;
        }
    }

    // ------------------------------------------------------------------
    // 5. Restore previous render target & HiDPI scale, composite lightmap (MULTIPLY)
    // ------------------------------------------------------------------
    SDL_SetRenderTarget(renderer, prevTarget);
    SDL_RenderSetScale(renderer, prevScaleX, prevScaleY);

    SDL_SetTextureBlendMode(lightmapTex_.get(), SDL_BLENDMODE_MOD);
    SDL_SetTextureColorMod(lightmapTex_.get(), 255, 255, 255);
    SDL_SetTextureAlphaMod(lightmapTex_.get(), 255);
    SDL_RenderCopy(renderer, lightmapTex_.get(), nullptr, &drawRect);

    // ------------------------------------------------------------------
    // 6. Direct Additive Bloom Pass for intense emissives
    // ------------------------------------------------------------------
    if(!bloomQueue_.empty() && lightAtlasTex_) {
        ScopedClipRect clip(renderer, drawRect, !screenborder->drawsOffscreen());
        SDL_SetTextureBlendMode(lightAtlasTex_.get(), SDL_BLENDMODE_ADD);

        for(const BloomGlow& glow : bloomQueue_) {
            if(glow.radius <= 1.0f || glow.a == 0) continue;
            if(glow.x + glow.radius < static_cast<float>(drawRect.x)
               || glow.x - glow.radius > static_cast<float>(drawRect.x + drawRect.w)
               || glow.y + glow.radius < static_cast<float>(drawRect.y)
               || glow.y - glow.radius > static_cast<float>(drawRect.y + drawRect.h)) {
                continue;
            }
            SDL_SetTextureColorMod(lightAtlasTex_.get(), glow.r, glow.g, glow.b);
            SDL_SetTextureAlphaMod(lightAtlasTex_.get(), glow.a);
            const int r = std::max(2, static_cast<int>(std::lround(glow.radius)));
            SDL_Rect dst{
                static_cast<int>(std::lround(glow.x)) - r,
                static_cast<int>(std::lround(glow.y)) - r,
                r * 2,
                r * 2
            };
            SDL_RenderCopy(renderer, lightAtlasTex_.get(), &kRadialGlowRect, &dst);
        }
    }
}
