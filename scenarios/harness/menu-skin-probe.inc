#include <FileClasses/GFXManager.h>
#include <FileClasses/LoadSavePNG.h>
#include <FileClasses/TextManager.h>
#include <GUI/TextBox.h>
#include <INIMap/MapCatalogue.h>
#include <INIMap/MapLibrary.h>
#include <INIMap/UserMaps.h>
#include <Menu/CustomGameMenu.h>
#include <Menu/PlaySetup.h>
#include <misc/RazorMissionsCampaign.h>
#include <misc/HighResTextureScale.h>
#include <misc/MegaDriveGraphics.h>
#include <misc/MenuPalette.h>
#include <misc/draw_util.h>

#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>

// Release builds link SDL 2, which cannot scale 8-bit palette surfaces. Homebrew's sdl2-compat can,
// so apply the SDL 2 limit here or this scenario would pass on a Homebrew build with the bug present.
extern "C" __attribute__((weak)) int SDL_UpperBlitScaled(SDL_Surface* src, const SDL_Rect* srcRect,
                                                         SDL_Surface* dst, SDL_Rect* dstRect) {
    const int srcW = srcRect ? srcRect->w : src->w, srcH = srcRect ? srcRect->h : src->h;
    const int dstW = dstRect ? dstRect->w : dst->w, dstH = dstRect ? dstRect->h : dst->h;
    if(src->format->BitsPerPixel == 8 && (srcW != dstW || srcH != dstH))
        return SDL_SetError("Blit combination not supported");
    static const auto real = reinterpret_cast<decltype(&SDL_UpperBlitScaled)>(dlsym(RTLD_NEXT, "SDL_UpperBlitScaled"));
    return real(src, srcRect, dst, dstRect);
}

// The profile saves no UI Skin, so this also proves that a new player starts on Modern.
// The graphics manager has already loaded the Modern artwork when this runs.
int runMenuSkinProbe() {
    if(!MenuTheme::isCinematic()) throw std::runtime_error("The Modern skin is not active");
    MainMenu menu;
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    SDL_RenderClear(renderer);
    menu.draw();
    auto image = renderReadSurface(renderer);
    const std::string path = std::string(std::getenv("SCENARIO_OUT")) + "/modern.png";
    if(!image || SavePNG(image.get(), path.c_str()) != 0) throw std::runtime_error("The Modern title screen did not draw");

    // Verify Mega Drive graphics mode initializes GFXManager cleanly (no crash during
    // UI_MapEditor_* construction) and loads the real RGBA sprite sheets.
    const int prevStyle = settings.video.graphicsStyle;
    settings.video.graphicsStyle = GRAPHICS_STYLE_MEGADRIVE;
    auto mdGfx = std::make_unique<GFXManager>();
    // Match start calls invalidateAllSpriteTextures(); pre-colored Mega Drive house surfaces must survive.
    mdGfx->invalidateAllSpriteTextures();
    SDL_Surface* mdTerrain = mdGfx->megaDriveObjPic[ObjPic_Terrain][HOUSE_HARKONNEN][1].get();
    SDL_Surface* mdTank = mdGfx->megaDriveObjPic[ObjPic_Tank_Base][HOUSE_ATREIDES][1].get();
    if(!mdTerrain || mdTerrain->format->BytesPerPixel != 4 || mdTerrain->w != 352 || mdTerrain->h != 256)
        throw std::runtime_error("Mega Drive terrain sprite sheet failed to load");
    // Verify none of the 16 Mega Drive dune bitmask tiles (indices 20..35) are blank flat sand (index 3).
    {
        auto tileDiffsFromSand = [](SDL_Surface* s, int idx) {
            const int sx0 = 3 * 32, sy0 = 0;
            const int tx0 = (idx % 11) * 32, ty0 = (idx / 11) * 32;
            int diffs = 0;
            for(int y = 0; y < 32; ++y) {
                const Uint32* sRow = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(s->pixels) + (sy0 + y) * s->pitch);
                const Uint32* tRow = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(s->pixels) + (ty0 + y) * s->pitch);
                for(int x = 0; x < 32; ++x)
                    if(tRow[tx0 + x] != sRow[sx0 + x]) ++diffs;
            }
            return diffs;
        };
        for(int idx = 20; idx < 36; ++idx) {
            if(tileDiffsFromSand(mdTerrain, idx) < 20)
                throw std::runtime_error("Mega Drive dune bitmask tile " + std::to_string(idx) + " is unexpectedly blank sand");
            // 4-corner Marching Squares dune guard (NW=1, NE=2, SE=4, SW=8): any border whose two
            // endpoints are both 0 faces plain sand and must have zero dark dune ridge pixels (r < 130).
            const int cm = idx - 20;
            const int tx0 = (idx % 11) * 32, ty0 = (idx / 11) * 32;
            auto checkSandEdge = [&](bool isRow, int fixedCoord, const char* side) {
                for(int k = 0; k < 32; ++k) {
                    const int px = isRow ? (tx0 + k) : (tx0 + fixedCoord);
                    const int py = isRow ? (ty0 + fixedCoord) : (ty0 + k);
                    const Uint32* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(mdTerrain->pixels) + py * mdTerrain->pitch);
                    Uint8 r, g, b, a;
                    SDL_GetRGBA(row[px], mdTerrain->format, &r, &g, &b, &a);
                    if(a > 0 && r < 130)
                        throw std::runtime_error("Mega Drive dune tile " + std::to_string(idx) + " has dark ridge cutoff on sand-facing " + side + " edge");
                }
            };
            if((cm & (1 | 2)) == 0) checkSandEdge(true, 0, "north");
            if((cm & (2 | 4)) == 0) checkSandEdge(false, 31, "east");
            if((cm & (4 | 8)) == 0) checkSandEdge(true, 31, "south");
            if((cm & (8 | 1)) == 0) checkSandEdge(false, 0, "west");
        }
        // Verify all 16 Mega Drive mountain bitmask tiles (indices 36..51) are non-blank, and the
        // interior plateau tile (index 51 = TerrainTile_MountainFull) tiles seamlessly without a
        // black cliff-bar band along its bottom edge (the regression from using metatile #163).
        for(int idx = 36; idx < 52; ++idx) {
            if(tileDiffsFromSand(mdTerrain, idx) < 20)
                throw std::runtime_error("Mega Drive mountain bitmask tile " + std::to_string(idx) + " is unexpectedly blank");
        }
        const int mx0 = (51 % 11) * 32, my0 = (51 / 11) * 32;
        int blackCliffPixels = 0;
        for(int y = 0; y < 32; ++y) {
            const Uint32* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(mdTerrain->pixels) + (my0 + y) * mdTerrain->pitch);
            const Uint32* halfRow = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(mdTerrain->pixels) + (my0 + (y % 16)) * mdTerrain->pitch);
            for(int x = 0; x < 32; ++x) {
                if(row[mx0 + x] != halfRow[mx0 + x])
                    throw std::runtime_error("Mega Drive mountain interior tile (51) does not repeat seamlessly vertically");
                Uint8 r, g, b, a;
                SDL_GetRGBA(row[mx0 + x], mdTerrain->format, &r, &g, &b, &a);
                if(a > 0 && r <= 10 && g <= 10 && b <= 10) ++blackCliffPixels;
            }
        }
        if(blackCliffPixels > 0)
            throw std::runtime_error("Mega Drive mountain interior tile (51) contains black cliff-bar pixels (" + std::to_string(blackCliffPixels) + ")");
    }
    if(!mdTank || mdTank->format->BytesPerPixel != 4)
        throw std::runtime_error("Mega Drive Atreides tank sprite sheet failed to survive invalidateAllSpriteTextures");
    // Verify Atreides and Harkonnen Refineries keep authentic neutral Mega Drive bodies
    // while the animated bottom-left lamp keeps each house's colour across invalidateAllSpriteTextures().
    SDL_Surface* refHark = mdGfx->megaDriveObjPic[ObjPic_Refinery][HOUSE_HARKONNEN][1].get();
    SDL_Surface* refAtr  = mdGfx->megaDriveObjPic[ObjPic_Refinery][HOUSE_ATREIDES][1].get();
    if(!refHark || !refAtr) throw std::runtime_error("Mega Drive per-house Refinery surface missing after invalidation");
    constexpr int kRefFrameW = 96; // 3x2 tiles at zoom 1 (32px per tile)
    constexpr int kFrame2X = 2 * kRefFrameW;
    SDL_Surface* lampHark = mdGfx->megaDriveObjPic[ObjPic_MegaDriveHouseLamp][HOUSE_HARKONNEN][1].get();
    SDL_Surface* lampAtr  = mdGfx->megaDriveObjPic[ObjPic_MegaDriveHouseLamp][HOUSE_ATREIDES][1].get();
    if(!lampHark || !lampAtr || lampHark->w != 8 * lampHark->h)
        throw std::runtime_error("Mega Drive house lamp must survive invalidation with its eight frames");
    long long hBadgeR = 0, hBadgeB = 0, aBadgeR = 0, aBadgeB = 0;
    for(int y = 0; y < lampHark->h; ++y) {
        const Uint32* hRow = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(lampHark->pixels) + y * lampHark->pitch);
        const Uint32* aRow = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(lampAtr->pixels) + y * lampAtr->pitch);
        for(int x = 0; x < lampHark->w; ++x) {
            Uint8 hr, hg, hb, ha, ar, ag, ab, aa;
            SDL_GetRGBA(hRow[x], lampHark->format, &hr, &hg, &hb, &ha);
            SDL_GetRGBA(aRow[x], lampAtr->format, &ar, &ag, &ab, &aa);
            if(ha == 0 || aa == 0) continue;
            hBadgeR += hr; hBadgeB += hb;
            aBadgeR += ar; aBadgeB += ab;
        }
    }
    int bodySame = 0, bodyTotal = 0;
    for(int y = 0; y < refHark->h; ++y) {
        const Uint32* hRow = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(refHark->pixels) + y * refHark->pitch);
        const Uint32* aRow = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(refAtr->pixels) + y * refAtr->pitch);
        for(int lx = 0; lx < kRefFrameW; ++lx) {
            const int x = kFrame2X + lx;
            ++bodyTotal;
            if(hRow[x] == aRow[x]) ++bodySame;
        }
    }
    if(!(hBadgeR > hBadgeB && aBadgeB > aBadgeR))
        throw std::runtime_error("Mega Drive house lamp lost its house colour after invalidateAllSpriteTextures");
    if(bodySame != bodyTotal)
        throw std::runtime_error("Mega Drive building body was unexpectedly recolored");
    // Real Mega Drive turrets carry no house orb (identical across houses), and Fremen uses bright CRAM yellow.
    const auto fremenRamp = MegaDriveGraphics::houseRamp(HOUSE_FREMEN);
    if(!(fremenRamp[0].r == 255 && fremenRamp[0].g == 255 && fremenRamp[0].b == 0
         && fremenRamp[1].r == 182 && fremenRamp[1].g == 182 && fremenRamp[1].b == 0))
        throw std::runtime_error("Mega Drive Fremen CRAM ramp must match ROM yellow (0x00EE / 0x00AA / 0x0022)");
    SDL_Surface* rtHark = mdGfx->megaDriveObjPic[ObjPic_RocketTurret][HOUSE_HARKONNEN][1].get();
    SDL_Surface* rtAtr  = mdGfx->megaDriveObjPic[ObjPic_RocketTurret][HOUSE_ATREIDES][1].get();
    if(!rtHark || !rtAtr || rtHark->w != rtAtr->w || rtHark->h != rtAtr->h)
        throw std::runtime_error("Mega Drive Rocket Turret sheet missing");
    for(int y = 0; y < rtHark->h; ++y) {
        const Uint32* hRow = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(rtHark->pixels) + y * rtHark->pitch);
        const Uint32* aRow = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(rtAtr->pixels) + y * rtAtr->pitch);
        for(int x = 0; x < rtHark->w; ++x)
            if(hRow[x] != aRow[x])
                throw std::runtime_error("Mega Drive Rocket Turret unexpectedly carries a house-colored badge");
    }
    if(!mdGfx->getZoomedObjPic(ObjPic_Windtrap, HOUSE_ATREIDES, 1))
        throw std::runtime_error("Mega Drive Windtrap texture generation failed");
    SDL_Surface* mdRadar = mdGfx->megaDriveObjPic[ObjPic_Radar][HOUSE_ATREIDES][1].get();
    if(!mdRadar || mdRadar->w != 6 * 64 || mdRadar->h != 64)
        throw std::runtime_error("Mega Drive Radar sheet must have 6 frames (384x64 at zoom 1)");
    for(const unsigned int bId : {ObjPic_LightFactory, ObjPic_HighTechFactory, ObjPic_IX, ObjPic_WOR}) {
        SDL_Surface* bSurf = mdGfx->megaDriveObjPic[bId][HOUSE_HARKONNEN][1].get();
        if(!bSurf || bSurf->format->BytesPerPixel != 4)
            throw std::runtime_error("Mega Drive building sheet missing");
        int nonBlack = 0;
        const int xStart = bSurf->w / 2;
        for(int y = 0; y < bSurf->h; ++y) {
            const Uint32* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(bSurf->pixels) + y * bSurf->pitch);
            for(int x = xStart; x < bSurf->w; ++x) {
                Uint8 r, g, b, a;
                SDL_GetRGBA(row[x], bSurf->format, &r, &g, &b, &a);
                if(a > 0 && (r | g | b) != 0) ++nonBlack;
            }
        }
        if(nonBlack < (bSurf->w - xStart) * bSurf->h / 2)
            throw std::runtime_error("Mega Drive building completed frame is unexpectedly black");
    }
    // Verify Dune 2R Beta gating: hidden from cycling and active style until enabled.
    const bool prevDune2RBeta = settings.video.dune2rBeta;
    settings.video.dune2rBeta = false;
    settings.video.graphicsStyle = GRAPHICS_STYLE_DUNE2R;
    if(GFXManager::activeGraphicsStyle() != GRAPHICS_STYLE_CLASSIC)
        throw std::runtime_error("Dune 2R style activated while Dune 2R Beta is disabled");
    if(nextGraphicsStyle(GRAPHICS_STYLE_MEGADRIVE, false) != GRAPHICS_STYLE_HIGHRES)
        throw std::runtime_error("Graphics toggle skipped High Res after Mega Drive");
    if(nextGraphicsStyle(GRAPHICS_STYLE_HIGHRES, false) != GRAPHICS_STYLE_SEGA_HIGHRES)
        throw std::runtime_error("Graphics toggle skipped Sega High Res after High Res");
    if(nextGraphicsStyle(GRAPHICS_STYLE_SEGA_HIGHRES, false) != GRAPHICS_STYLE_CLASSIC)
        throw std::runtime_error("Graphics toggle offered Dune 2R while Dune 2R Beta is disabled");
    if(nextGraphicsStyle(GRAPHICS_STYLE_SEGA_HIGHRES, true) != GRAPHICS_STYLE_DUNE2R)
        throw std::runtime_error("Graphics toggle skipped Dune 2R while Dune 2R Beta is enabled");

    // Verify High Res mode activates independently of Dune 2R and loads 3D-rendered assets + terrain + soft fog.
    settings.video.graphicsStyle = GRAPHICS_STYLE_HIGHRES;
    if(GFXManager::activeGraphicsStyle() != GRAPHICS_STYLE_HIGHRES)
        throw std::runtime_error("High Res graphics style failed to activate");
    if(mdGfx->isDune2RGraphicsActive() || mdGfx->getDune2RVisualBlend() != 0)
        throw std::runtime_error("High Res graphics style must remain distinct from Dune 2R");
    mdGfx->ensureHighResSpritesLoaded();
    for(unsigned int hrId : {ObjPic_Terrain, ObjPic_Terrain_Hidden, ObjPic_Terrain_HiddenFog,
                             ObjPic_RockDamage, ObjPic_SandDamage, ObjPic_ConstructionYard,
                             ObjPic_Tank_Base, ObjPic_Tank_Gun, ObjPic_Siegetank_Base, ObjPic_Siegetank_Gun,
                             ObjPic_Harvester, ObjPic_Palace, ObjPic_ExplosionLarge1}) {
        if(!mdGfx->highResBaseSurface[hrId])
            throw std::runtime_error("High Res sprite sheet missing for ObjPic " + std::to_string(hrId));
    }
    mdGfx->ensureHighResHouseVariant(ObjPic_Tank_Base, HOUSE_HARKONNEN);
    mdGfx->ensureHighResHouseVariant(ObjPic_Tank_Base, HOUSE_ATREIDES);
    SDL_Surface* hrHark = mdGfx->highResObjPic[ObjPic_Tank_Base][HOUSE_HARKONNEN][2].get();
    SDL_Surface* hrAtr  = mdGfx->highResObjPic[ObjPic_Tank_Base][HOUSE_ATREIDES][2].get();
    if(!hrHark || !hrAtr || hrHark->w != hrAtr->w || hrHark->h != hrAtr->h)
        throw std::runtime_error("High Res per-house tank sheets failed to generate");
    int houseDiffPx = 0;
    for(int y = 0; y < hrHark->h; ++y) {
        const auto* rH = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(hrHark->pixels) + y * hrHark->pitch);
        const auto* rA = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(hrAtr->pixels) + y * hrAtr->pitch);
        for(int x = 0; x < hrHark->w; ++x) {
            if(rH[x] != rA[x]) ++houseDiffPx;
        }
    }
    if(houseDiffPx < 100)
        throw std::runtime_error("High Res house tinting produced identical Harkonnen and Atreides tank sheets");

    // Verify city flags use the refined Dune pennant and style-matched house colours (not oversized SimCity pink).
    {
        if(!mdGfx->highResBaseSurface[ObjPic_CityFlag] || !mdGfx->highResHasHouseMask[ObjPic_CityFlag])
            throw std::runtime_error("High Res refined city flag sheet or house mask missing");
        if(mdGfx->highResBaseSurface[ObjPic_CityFlag]->w != 288
           || mdGfx->highResBaseSurface[ObjPic_CityFlag]->h != 72)
            throw std::runtime_error("High Res city flag must be 4 frames of 72x72 at 144 px/tile");
        mdGfx->ensureHighResHouseVariant(ObjPic_CityFlag, HOUSE_SARDAUKAR);
        SDL_Surface* sardFlag = mdGfx->highResObjPic[ObjPic_CityFlag][HOUSE_SARDAUKAR][2].get();
        if(!sardFlag)
            throw std::runtime_error("High Res Sardaukar city flag failed to generate");
        long long sumR = 0, sumG = 0, sumB = 0, clothCount = 0;
        const auto& flagMask = mdGfx->highResMask[ObjPic_CityFlag];
        for(int y = 0; y < sardFlag->h; ++y) {
            const auto* row = reinterpret_cast<const Uint32*>(
                static_cast<const Uint8*>(sardFlag->pixels) + y * sardFlag->pitch);
            for(int x = 0; x < sardFlag->w; ++x) {
                if(flagMask.pixels[static_cast<size_t>(y) * static_cast<size_t>(flagMask.w) + static_cast<size_t>(x)] > 200) {
                    Uint8 r = 0, g = 0, b = 0, a = 0;
                    SDL_GetRGBA(row[x], sardFlag->format, &r, &g, &b, &a);
                    if(a > 200) { sumR += r; sumG += g; sumB += b; ++clothCount; }
                }
            }
        }
        if(clothCount < 200 || sumB <= sumR || sumG >= sumR)
            throw std::runtime_error("High Res Sardaukar city flag must tint to Dune purple (B > R > G), not SimCity pink");

        SDL_Texture* hrCityFlagTex = mdGfx->getZoomedObjPic(ObjPic_CityFlag, HOUSE_SARDAUKAR, 2);
        if(!hrCityFlagTex || HighResTextureScale::densityOf(hrCityFlagTex) != HighResTextureScale::kOversampledClassicDensity)
            throw std::runtime_error("High Res city flag texture must register at 144 px/tile density");

        const SDL_Color hrSard = GFXManager::getStyleHouseColor(HOUSE_SARDAUKAR, 1);
        const SDL_Color hrFrem = GFXManager::getStyleHouseColor(HOUSE_FREMEN, 1);
        if(hrSard.r != 162 || hrSard.g != 58 || hrSard.b != 224)
            throw std::runtime_error("High Res Sardaukar style colour must match Dune purple {162,58,224}");
        if(hrFrem.r != 232 || hrFrem.g != 174 || hrFrem.b != 38)
            throw std::runtime_error("High Res Fremen style colour must match Dune gold {232,174,38}");

        for(int z = 0; z < NUM_ZOOMLEVEL; ++z) {
            SDL_Surface* classicFlag = mdGfx->objPic[ObjPic_CityFlag][HOUSE_HARKONNEN][z].get();
            const int expectedW = 32 * (z + 1);
            const int expectedH = 8 * (z + 1);
            if(!classicFlag || classicFlag->w != expectedW || classicFlag->h != expectedH)
                throw std::runtime_error("Classic city flag must use refined compact Dune pennant size at zoom " + std::to_string(z));
        }
    }

    // Verify Sega High Res mode: High Res 144 px/tile terrain/FX paired with native 32 px/tile Sega sprites
    // across base DuneCity/Vanilla and all three Mega Drive ROM hacks (Razor, Full Version, Tournament Edition).
    {
        auto& mods = ModManager::instance();
        const std::string savedMod = mods.getActiveModName();
        settings.video.graphicsStyle = GRAPHICS_STYLE_SEGA_HIGHRES;
        if(GFXManager::activeGraphicsStyle() != GRAPHICS_STYLE_SEGA_HIGHRES
           || !GFXManager::isHighResStyle()
           || !GFXManager::usesMegaDriveSprites())
            throw std::runtime_error("Sega High Res graphics style flags did not activate");
        const SDL_Color shrSard = GFXManager::getStyleHouseColor(HOUSE_SARDAUKAR, 1);
        if(shrSard.b <= shrSard.r)
            throw std::runtime_error("Sega High Res Sardaukar style colour must be Mega Drive purple, not SimCity pink");
        if(mdGfx->isDune2RGraphicsActive() || mdGfx->getDune2RVisualBlend() != 0)
            throw std::runtime_error("Sega High Res must remain distinct from Dune 2R");
        if(mdGfx->getMegaDriveMetatilesTex(1, 0) != nullptr)
            throw std::runtime_error("Sega High Res must render High Res terrain, not low-res Mega Drive metatiles");
        if(!mdGfx->getHighResSandMacroTex() || !mdGfx->getHighResSpiceMacroTex() || !mdGfx->getHighResTracksTex())
            throw std::runtime_error("Sega High Res failed to load High Res terrain macro/tracks textures");

        SDL_Texture* shrTerrain = mdGfx->getZoomedObjPic(ObjPic_Terrain, HOUSE_HARKONNEN, 2);
        SDL_Texture* shrTank = mdGfx->getZoomedObjPic(ObjPic_Tank_Base, HOUSE_ATREIDES, 2);
        SDL_Texture* shrRefinery = mdGfx->getZoomedObjPic(ObjPic_Refinery, HOUSE_ATREIDES, 2);
        SDL_Texture* shrLamp = mdGfx->getZoomedObjPic(ObjPic_MegaDriveHouseLamp, HOUSE_ATREIDES, 2);
        SDL_Texture* shrExplosion = mdGfx->getZoomedObjPic(ObjPic_ExplosionLarge1, HOUSE_HARKONNEN, 2);
        if(!shrTerrain || HighResTextureScale::densityOf(shrTerrain) != HighResTextureScale::kOversampledClassicDensity)
            throw std::runtime_error("Sega High Res terrain must use 144 px/tile High Res density");
        if(!shrExplosion || HighResTextureScale::densityOf(shrExplosion) != HighResTextureScale::kOversampledClassicDensity)
            throw std::runtime_error("Sega High Res explosions must use 144 px/tile High Res density");
        if(!shrTank || HighResTextureScale::densityOf(shrTank) != HighResTextureScale::kSegaHighResDensity
           || !shrRefinery || HighResTextureScale::densityOf(shrRefinery) != HighResTextureScale::kSegaHighResDensity
           || !shrLamp || HighResTextureScale::densityOf(shrLamp) != HighResTextureScale::kSegaHighResDensity)
            throw std::runtime_error("Sega High Res units/buildings/lamps must use 3x HD Sega density (6)");

        auto texDims = [](SDL_Texture* tex) {
            int w = 0, h = 0;
            if(tex) SDL_QueryTexture(tex, nullptr, nullptr, &w, &h);
            return std::pair<int, int>{w, h};
        };

        // 1. Razor Missions: 3x2 Light Factory, 2x2 Hi-Tech Factory, 2-row recoil turrets, hack units & Razor UI.
        if(!mods.setActiveMod("Razor")) throw std::runtime_error("Sega High Res probe could not activate Razor");
        if(!GFXManager::usesRazorSheets() || !GFXManager::usesRazorUI())
            throw std::runtime_error("Sega High Res did not enable Razor sheets/UI in Razor mod");
        if(texDims(mdGfx->getZoomedObjPic(ObjPic_LightFactory, HOUSE_ATREIDES, 2)) != std::pair<int, int>{576 * 3, 64 * 3})
            throw std::runtime_error("Sega High Res Razor Light Factory must be 3x2 at 96 px/tile (1728x192)");
        if(texDims(mdGfx->getZoomedObjPic(ObjPic_HighTechFactory, HOUSE_ATREIDES, 2)) != std::pair<int, int>{512 * 3, 64 * 3})
            throw std::runtime_error("Sega High Res Razor Hi-Tech Factory must be 2x2 at 96 px/tile (1536x192)");
        if(texDims(mdGfx->getZoomedObjPic(ObjPic_Tank_Gun, HOUSE_ATREIDES, 2)) != std::pair<int, int>{256 * 3, 64 * 3})
            throw std::runtime_error("Sega High Res Razor Tank Gun must have 2 recoil rows at 96 px/tile (768x192)");
        for(unsigned int id : {ObjPic_RhinoBase, ObjPic_WolverineBase, ObjPic_EradicatorBase,
                               ObjPic_EliteLauncherGunTornie, ObjPic_SonicTrike, ObjPic_RocketTrike,
                               ObjPic_GasInfantry, ObjPic_EliteOrnithopter, ObjPic_Harvester_Sand}) {
            SDL_Texture* t = mdGfx->getZoomedObjPic(id, HOUSE_HARKONNEN, 2);
            if(!t || HighResTextureScale::densityOf(t) != HighResTextureScale::kSegaHighResDensity)
                throw std::runtime_error("Sega High Res Razor hack sprite missing for ObjPic " + std::to_string(id));
        }
        if(!mdGfx->getSmallDetailPic(Picture_FlameTank, HOUSE_HARKONNEN))
            throw std::runtime_error("Sega High Res Razor build icon missing");

        // 2. Full Version: 3x2 Light Factory, 3x2 Hi-Tech Factory, MLRS/Annihilator/Sandstorm/SonicFremen/SU-33, no Razor UI.
        if(!mods.setActiveMod("FullVersion")) throw std::runtime_error("Sega High Res probe could not activate FullVersion");
        if(!GFXManager::usesRazorSheets() || GFXManager::usesRazorUI())
            throw std::runtime_error("Sega High Res Full Version sheet/UI flags mismatch");
        if(texDims(mdGfx->getZoomedObjPic(ObjPic_LightFactory, HOUSE_ATREIDES, 2)) != std::pair<int, int>{576 * 3, 64 * 3})
            throw std::runtime_error("Sega High Res Full Version Light Factory must be 3x2 at 96 px/tile (1728x192)");
        if(texDims(mdGfx->getZoomedObjPic(ObjPic_HighTechFactory, HOUSE_ATREIDES, 2)) != std::pair<int, int>{768 * 3, 64 * 3})
            throw std::runtime_error("Sega High Res Full Version Hi-Tech Factory must be 3x2 at 96 px/tile (2304x192)");
        for(unsigned int id : {ObjPic_WolverineBase, ObjPic_EliteLauncherGunTornie, ObjPic_ChemicalSiegeTankGunTornie,
                               ObjPic_SonicTrike, ObjPic_GasInfantry, ObjPic_EliteOrnithopter, ObjPic_Harvester_Sand}) {
            SDL_Texture* t = mdGfx->getZoomedObjPic(id, HOUSE_ATREIDES, 2);
            if(!t || HighResTextureScale::densityOf(t) != HighResTextureScale::kSegaHighResDensity)
                throw std::runtime_error("Sega High Res Full Version hack sprite missing for ObjPic " + std::to_string(id));
        }

        // 3. Tournament Edition: 3x2 Light Factory, 2x2 Hi-Tech Factory, Sand Snake & Orka, Harkonnen Barracks only for Harkonnen.
        if(!mods.setActiveMod("TournamentEdition")) throw std::runtime_error("Sega High Res probe could not activate TournamentEdition");
        if(!GFXManager::usesRazorSheets() || GFXManager::usesRazorUI())
            throw std::runtime_error("Sega High Res Tournament Edition sheet/UI flags mismatch");
        if(texDims(mdGfx->getZoomedObjPic(ObjPic_LightFactory, HOUSE_ATREIDES, 2)) != std::pair<int, int>{576 * 3, 64 * 3})
            throw std::runtime_error("Sega High Res Tournament Edition Light Factory must be 3x2 at 96 px/tile (1728x192)");
        if(texDims(mdGfx->getZoomedObjPic(ObjPic_HighTechFactory, HOUSE_ATREIDES, 2)) != std::pair<int, int>{512 * 3, 64 * 3})
            throw std::runtime_error("Sega High Res Tournament Edition Hi-Tech Factory must be 2x2 at 96 px/tile (1536x192)");
        for(unsigned int id : {ObjPic_RocketTrike, ObjPic_EliteOrnithopter, ObjPic_DeviatorGunTornie, ObjPic_Harvester_Sand}) {
            SDL_Texture* t = mdGfx->getZoomedObjPic(id, HOUSE_ORDOS, 2);
            if(!t || HighResTextureScale::densityOf(t) != HighResTextureScale::kSegaHighResDensity)
                throw std::runtime_error("Sega High Res Tournament Edition hack sprite missing for ObjPic " + std::to_string(id));
        }

        // 4. Returning to base mod restores 2x2 Light Factory, 3x2 Hi-Tech Factory, and clears hack-only sheets.
        mods.setActiveMod(savedMod);
        if(GFXManager::usesRazorSheets())
            throw std::runtime_error("Sega High Res kept Razor sheets active outside Sega hacks");
        if(texDims(mdGfx->getZoomedObjPic(ObjPic_LightFactory, HOUSE_ATREIDES, 2)) != std::pair<int, int>{384 * 3, 64 * 3})
            throw std::runtime_error("Sega High Res base Light Factory did not restore to 2x2 at 96 px/tile (1152x192)");
        if(texDims(mdGfx->getZoomedObjPic(ObjPic_HighTechFactory, HOUSE_ATREIDES, 2)) != std::pair<int, int>{768 * 3, 64 * 3})
            throw std::runtime_error("Sega High Res base Hi-Tech Factory did not restore to 3x2 at 96 px/tile (2304x192)");
    }

    // Verify Dune 2R style activates cleanly once Dune 2R Beta is enabled (no Dune2R mod required).
    settings.video.dune2rBeta = true;
    settings.video.graphicsStyle = GRAPHICS_STYLE_DUNE2R;
    mdGfx->setDune2RVisualsEnabled(true, true);
    mdGfx->prepareMissionGraphics();
    if(!mdGfx->isDune2RGraphicsActive() || mdGfx->getDune2RVisualBlend() != SDL_ALPHA_OPAQUE)
        throw std::runtime_error("Dune 2R graphics style failed to activate on vanilla mod");
    const SDL_Rect d2rSample{0, 0, 32, 32};
    if(!mdGfx->drawEnhancedTerrain(Terrain_Rock, 15, d2rSample, 0, 0, false))
        throw std::runtime_error("Dune 2R bundled terrain did not render via Graphics Style toggle");
    settings.video.graphicsStyle = prevStyle;
    settings.video.dune2rBeta = prevDune2RBeta;

    // Verify retired bundled mods are absent from choices and deduplicated Jericho/ArcaKev
    // still resolve both their own campaign files and shared Tornie base assets.
    {
        auto& mods = ModManager::instance();
        const std::string prevMod = mods.getActiveModName();
        const auto choices = mods.listModChoices();
        for(const char* retired : {"TornieLite", "JerichoLite", "ArcaKevLite",
                                   "community-93d3ab43ccc64ade", "community-c8baed9d35d53315"}) {
            for(const auto& c : choices) {
                if(c.name == retired)
                    throw std::runtime_error(std::string("Retired mod still listed: ") + retired);
            }
        }
        for(const char* sharedMod : {"Jericho", "ArcaKev"}) {
            if(!mods.setActiveMod(sharedMod))
                throw std::runtime_error(std::string("Failed to activate deduplicated mod: ") + sharedMod);
            if(!pFileManager->exists("MentatCat_Wildspade.png") || !pFileManager->exists("TechCenterIcon.png")
               || !pFileManager->exists("CORRUPT.VOC"))
                throw std::runtime_error(std::string("Shared Tornie asset lookup failed in ") + sharedMod);
            if(!pFileManager->openCampaignFile("CampaignPlan.ini")
               || !pFileManager->openCampaignFile("REGIONA.INI"))
                throw std::runtime_error(std::string("Campaign lookup failed in ") + sharedMod);
        }
        mods.setActiveMod(prevMod);
    }

    // Guard rail for UTF-8 TextBox truncation (GitHub #171): multi-byte characters typed at maxTextLength
    // must be inserted whole rather than sliced after their first byte.
    {
        auto sendUtf8 = [](TextBox& box, const char* utf8) {
            SDL_TextInputEvent ev{};
            ev.type = SDL_TEXTINPUT;
            std::strncpy(ev.text, utf8, sizeof(ev.text) - 1);
            box.handleTextInput(ev);
        };
        TextBox box;
        box.setActive(true);
        box.setMaximumTextLength(3);
        sendUtf8(box, "ab\xD0\x94"); // "abД" (2-byte Cyrillic at the 3-char limit)
        sendUtf8(box, "\xC3\xA9");   // "é" must be ignored past limit
        if(box.getText() != "ab\xD0\x94")
            throw std::runtime_error("TextBox corrupted 2-byte UTF-8 character at maxTextLength");

        box.setText("");
        sendUtf8(box, "ab\xED\x95\x9C"); // "ab한" (3-byte Hangul at the 3-char limit)
        sendUtf8(box, "x");
        if(box.getText() != "ab\xED\x95\x9C")
            throw std::runtime_error("TextBox corrupted 3-byte UTF-8 character at maxTextLength");

        if(utf8Substr("\xD0\x9A\xD0\xB8\xD1\x80\xD0\xB8\xD0\xBB\xD0\xBB\xD0\xB8\xD1\x86\xD0\xB0\xD0\x94", 0, 9)
           != "\xD0\x9A\xD0\xB8\xD1\x80\xD0\xB8\xD0\xBB\xD0\xBB\xD0\xB8\xD1\x86\xD0\xB0")
            throw std::runtime_error("utf8Substr failed on 2-byte Cyrillic string");
    }

    // Guard rail for shared campaign briefings: a language's first (nominative) house form must be
    // replaced by the other house's form, not erased.
    {
        const auto previousForms = pTextManager->houseForms;
        pTextManager->houseForms = { { "Harkonnen", { "Aa", "Ab" } }, { "Fremen", { "Ba", "Bb" } } };
        const std::string replaced = pTextManager->replaceHouseNames("Aa, Ab.", { "Fremen", "Atreides", "Ordos", "Sardaukar" });
        pTextManager->houseForms = previousForms;
        if(replaced != "Ba, Bb.")
            throw std::runtime_error("House name replacement is wrong: " + replaced);
    }

    // Guard rail for the map chooser: every bundled map has its tags, campaigns and skirmish maps stay apart,
    // the search finds them, and a campaign mission brings the mod it was made for.
    {
        const auto fail = [](const std::string& what) { throw std::runtime_error("Map chooser: " + what); };
        const auto folders = MapLibrary::bundledFolders();
        if(folders.size() != 14) fail("expected 14 bundled folders, found " + std::to_string(folders.size()));
        size_t files = 0;
        for(const auto& folder : folders)
            for(const auto& file : getFileNamesList(folder.path, "ini", true)) files += MapCatalogue::isMapFile(file);
        const auto maps = MapLibrary::load();
        const auto bundled = std::count_if(maps.begin(), maps.end(), [&](const MapLibrary::Map& map) {
            return std::any_of(folders.begin(), folders.end(), [&](const auto& folder) { return map.path.rfind(folder.path, 0) == 0; });
        });
        if(files < 500 || bundled != static_cast<std::ptrdiff_t>(files))
            fail(std::to_string(files) + " bundled files but " + std::to_string(bundled) + " in the list");
        for(const auto& map : maps)
            if(map.title.empty() || map.collection.empty() || map.modLabel.empty() || map.width <= 0 || map.height <= 0 || map.players <= 0)
                fail("incomplete tags for " + map.path);
        for(int set = 0; set < static_cast<int>(RazorMissionsCampaign::kSets.size()); ++set)
            if(!RazorMissionsCampaign::available(set)) fail("campaign files missing for set " + std::to_string(set));

        CustomPlaySetup setup;
        setup.mods = ModManager::instance().listModChoices();
        for(size_t i = 0; i < setup.mods.size(); ++i) if(setup.mods[i].name == ModManager::instance().getActiveModName()) setup.mod = static_cast<int>(i);
        const auto save = [](CustomGameMenu& chooser, const char* name) {
            SDL_RenderClear(renderer);
            chooser.draw();
            auto picture = renderReadSurface(renderer);
            const std::string file = std::string(std::getenv("SCENARIO_OUT")) + "/maps-" + name + ".png";
            if(!picture || SavePNG(picture.get(), file.c_str()) != 0) throw std::runtime_error("The map chooser did not draw");
        };
        const auto type = [](CustomGameMenu& chooser, const char* text) {
            chooser.searchBox.setText(text);
            chooser.onSearchChange();
        };
        {
            const auto opened = SDL_GetTicks();
            CustomGameMenu chooser(false, false, &setup);
            SDL_Log("Map chooser opened in %u ms", SDL_GetTicks() - opened);
            if(chooser.visibleMaps.size() < 190 || !chooser.selectedMap() || chooser.selectedMap()->stars != 5)
                fail("does not open on the most played skirmish maps");
            save(chooser, "all");
            const auto typed = SDL_GetTicks();
            type(chooser, "razor ordos");
            SDL_Log("Map search took %u ms", SDL_GetTicks() - typed);
            if(chooser.visibleMaps.size() != 36) fail("\"razor ordos\" finds " + std::to_string(chooser.visibleMaps.size()) + " maps instead of 36 missions");
            if(chooser.availableMods[chooser.modDropDown.getSelectedIndex()].name != "Razor") fail("a Razor mission does not choose the Razor mod");
            save(chooser, "search");
            type(chooser, "");
            if(chooser.visibleMaps.size() < 190) fail("clearing the search does not return to the folder");
            if(!chooser.availableMods[chooser.modDropDown.getSelectedIndex()].matchesSelectionName(chooser.playerMod))
                fail("a skirmish map does not return to the player's mod");
            type(chooser, "no such map");
            if(!chooser.visibleMaps.empty() || chooser.nextButton.isEnabled()) fail("Next stays enabled without a map");
            save(chooser, "none");
            chooser.clearFilters();
            chooser.folder = "*missions";
            chooser.rebuildMapList();
            save(chooser, "missions");
        }
    }

    // Guard rail for the key list of INI files: keys stay in order when the last one is removed or a section emptied.
    {
        INIFile ini(true, "");
        const auto keys = [&ini]() { std::string names; for(const auto& key : ini.getSection("A")) names += key.getKeyName(); return names; };
        for(const char* key : {"a", "b", "c"}) ini.setStringValue("A", key, "1");
        ini.removeKey("A", "c");
        ini.setStringValue("A", "d", "1");
        if(keys() != "abd") throw std::runtime_error("INI keys out of order after a removal: " + keys());
        for(const char* key : {"a", "b", "d"}) ini.removeKey("A", key);
        ini.setStringValue("A", "e", "1");
        if(keys() != "e") throw std::runtime_error("INI keys wrong after emptying a section: " + keys());
    }

    // Guard rail for moving the player's maps into one folder: nothing is lost or overwritten, a map keeps its
    // revision details, and a second run changes nothing.
    {
        namespace fs = std::filesystem;
        const auto fail = [](const std::string& what) { throw std::runtime_error("My maps: " + what); };
        const fs::path root = fs::path(std::getenv("SCENARIO_OUT")) / "map-move", old = root / "old", target = root / "My maps";
        fs::create_directories(old);
        fs::create_directories(target);
        const auto put = [](const fs::path& path, const char* text) { std::ofstream(path, std::ios::binary) << text; };
        const auto has = [](const fs::path& path, const std::string& text) { return fs::exists(path) && readCompleteFile(path.string()) == text; };
        put(old / "New.ini", "new");        put(old / "New.ini.workshop.ini", "new details");
        put(old / "Same.ini", "same");      put(target / "Same.ini", "same");      put(target / "Same.ini.workshop.ini", "same details");
        put(old / "Other.ini", "mine");     put(old / "Other.ini.workshop.ini", "my details");    put(target / "Other.ini", "theirs");
        put(old / "Half.ini", "half");      put(target / "Half.ini.workshop.ini", "half details");      // stopped in between
        put(old / "Notes.md", "notes");
        UserMaps::moveAll(old, target);
        UserMaps::moveAll(old, target);
        if(fs::exists(old)) fail("the old folder is still there");
        if(!has(target / "New.ini", "new") || !has(target / "New.ini.workshop.ini", "new details")) fail("a map or its details are lost");
        if(!has(target / "Same.ini", "same") || fs::exists(target / "Same (2).ini")) fail("an identical map is doubled");
        if(!has(target / "Other.ini", "theirs") || !has(target / "Other (2).ini", "mine") || !has(target / "Other (2).ini.workshop.ini", "my details"))
            fail("a map with a taken name is overwritten or lost");
        if(!has(target / "Half.ini", "half") || !has(target / "Half.ini.workshop.ini", "half details")) fail("an interrupted move is not finished");
        if(!has(target / "Notes.md", "notes")) fail("another file is lost");
        if(UserMaps::directories() != std::vector<std::string>{UserMaps::directory()}) fail("an empty old folder is still listed");
    }

    SDL_Log("SCENARIO_PASS: menu_skin_modern");
    return MENU_QUIT_DEFAULT;
}
