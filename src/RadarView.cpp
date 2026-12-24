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

#include <RadarView.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>

#include <Game.h>
#include <Map.h>
#include <House.h>
#include <ScreenBorder.h>
#include <Tile.h>
#include <SoundPlayer.h>
#include <units/AmbientAirplane.h>
#include <units/UnitBase.h>
#include <sand.h>

#include <algorithm>
#include <cstdlib>

#include <globals.h>

#include <misc/draw_util.h>


RadarView::RadarView()
 : RadarViewBase(), currentRadarMode(RadarMode::RadarOff), animFrame(NUM_STATIC_FRAMES - 1), animCounter(NUM_STATIC_FRAME_TIME)
{
    radarStaticAnimation = pGFXManager->getUIGraphic(UI_RadarAnimation);

    radarSurface = sdl2::surface_ptr{ SDL_CreateRGBSurface(0, 128, 128, SCREEN_BPP, RMASK, GMASK, BMASK, AMASK) };
    if(radarSurface == nullptr) {
        THROW(std::runtime_error, "RadarView::RadarView(): Cannot create new surface!");
    }
    SDL_FillRect(radarSurface.get(), nullptr, COLOR_BLACK);

    radarTexture = sdl2::texture_ptr{ SDL_CreateTexture(renderer, SCREEN_FORMAT, SDL_TEXTUREACCESS_STREAMING, 128, 128) };
}


RadarView::~RadarView() = default;

int RadarView::getMapSizeX() const {
    return currentGameMap->getSizeX();
}

int RadarView::getMapSizeY() const {
    return currentGameMap->getSizeY();
}


void RadarView::draw(Point position)
{
    SDL_Rect radarPosition = { position.x + RADARVIEW_BORDERTHICKNESS, position.y + RADARVIEW_BORDERTHICKNESS, RADARWIDTH, RADARHEIGHT};

    switch(currentRadarMode) {
        case RadarMode::RadarOff:
        case RadarMode::RadarOn: {
            int mapSizeX = currentGameMap->getSizeX();
            int mapSizeY = currentGameMap->getSizeY();

            RadarScaleInfo scaleInfo = calculateScaleAndOffsets(mapSizeX, mapSizeY);

            const bool observing = currentGame->isObserving();
            const Uint32 cycle = currentGame->getGameCycleCount();
            const bool dirty = !radarSurfaceValid
                || lastRadarCycle != cycle
                || lastRadarMode != currentRadarMode
                || lastRadarObserving != observing
                || lastRadarDebug != debug
                || lastRadarLocalHouse != pLocalHouse
                || lastRadarMap != currentGameMap
                || lastRadarScaledWidth != scaleInfo.scaledWidth
                || lastRadarScaledHeight != scaleInfo.scaledHeight;

            if(dirty) {
                updateRadarSurface(mapSizeX, mapSizeY, scaleInfo);
                SDL_UpdateTexture(radarTexture.get(), nullptr, radarSurface->pixels, radarSurface->pitch);
                radarSurfaceValid = true;
                lastRadarCycle = cycle;
                lastRadarMode = currentRadarMode;
                lastRadarObserving = observing;
                lastRadarDebug = debug;
                lastRadarLocalHouse = pLocalHouse;
                lastRadarMap = currentGameMap;
                lastRadarScaledWidth = scaleInfo.scaledWidth;
                lastRadarScaledHeight = scaleInfo.scaledHeight;
            }

            SDL_Rect dest = calcDrawingRect(radarTexture.get(), radarPosition.x, radarPosition.y);
            SDL_RenderCopy(renderer, radarTexture.get(), nullptr, &dest);

            SDL_Rect radarRect;
            const float viewLeftTiles = screenborder->getLeft() / static_cast<float>(TILESIZE);
            const float viewTopTiles = screenborder->getTop() / static_cast<float>(TILESIZE);
            const float viewWidthTiles = (screenborder->getRight() - screenborder->getLeft()) / static_cast<float>(TILESIZE);
            const float viewHeightTiles = (screenborder->getBottom() - screenborder->getTop()) / static_cast<float>(TILESIZE);

            radarRect.x = static_cast<int>(std::floor(viewLeftTiles * scaleInfo.scale)) + scaleInfo.offsetX;
            radarRect.y = static_cast<int>(std::floor(viewTopTiles * scaleInfo.scale)) + scaleInfo.offsetY;
            radarRect.w = std::max(1, static_cast<int>(std::ceil(viewWidthTiles * scaleInfo.scale)));
            radarRect.h = std::max(1, static_cast<int>(std::ceil(viewHeightTiles * scaleInfo.scale)));

            const int mapLeft = scaleInfo.offsetX;
            const int mapTop = scaleInfo.offsetY;
            const int mapRight = scaleInfo.offsetX + scaleInfo.scaledWidth;
            const int mapBottom = scaleInfo.offsetY + scaleInfo.scaledHeight;

            if(radarRect.x < mapLeft) {
                radarRect.w -= (mapLeft - radarRect.x);
                radarRect.x = mapLeft;
            }

            if(radarRect.y < mapTop) {
                radarRect.h -= (mapTop - radarRect.y);
                radarRect.y = mapTop;
            }

            radarRect.w = std::min(mapRight, radarRect.x + radarRect.w) - radarRect.x;
            radarRect.h = std::min(mapBottom, radarRect.y + radarRect.h) - radarRect.y;

            radarRect.w = std::max(0, radarRect.w);
            radarRect.h = std::max(0, radarRect.h);

            renderDrawRect( renderer,
                            radarPosition.x + radarRect.x,
                            radarPosition.y + radarRect.y,
                            radarPosition.x + (radarRect.x + radarRect.w),
                            radarPosition.y + (radarRect.y + radarRect.h),
                            COLOR_WHITE);

        } break;

        case RadarMode::AnimationRadarOff:
        case RadarMode::AnimationRadarOn: {
            SDL_Rect source = calcSpriteSourceRect( radarStaticAnimation,
                                                    animFrame % NUM_STATIC_ANIMATIONS_PER_ROW,
                                                    NUM_STATIC_ANIMATIONS_PER_ROW,
                                                    animFrame / NUM_STATIC_ANIMATIONS_PER_ROW,
                                                    (NUM_STATIC_FRAMES + NUM_STATIC_ANIMATIONS_PER_ROW - 1) / NUM_STATIC_ANIMATIONS_PER_ROW);
            SDL_Rect dest = calcSpriteDrawingRect(  radarStaticAnimation,
                                                    radarPosition.x,
                                                    radarPosition.y,
                                                    NUM_STATIC_ANIMATIONS_PER_ROW,
                                                    (NUM_STATIC_FRAMES + NUM_STATIC_ANIMATIONS_PER_ROW - 1) / NUM_STATIC_ANIMATIONS_PER_ROW);
            SDL_RenderCopy(renderer, radarStaticAnimation, &source, &dest);
        } break;
    }
}

void RadarView::update() {
    // An observer's minimap is not a faction's radar installation: it has no local house and
    // stays on regardless of any faction's radar or power. Keep this true on every update.
    // Tile::getRadarColor supplies the whole-map colours once the mode is on.
    if(currentGame != nullptr && currentGame->isObserving()) {
        if(currentRadarMode != RadarMode::RadarOn && currentRadarMode != RadarMode::AnimationRadarOn) {
            switchRadarMode(true);
        }
    } else if(pLocalHouse && pLocalHouse->hasRadarOn()) {
        if(currentRadarMode != RadarMode::RadarOn && currentRadarMode != RadarMode::AnimationRadarOn) {
            switchRadarMode(true);
        }
    } else {
        if(currentRadarMode != RadarMode::RadarOff && currentRadarMode != RadarMode::AnimationRadarOff) {
            switchRadarMode(false);
        }
    }

    switch(currentRadarMode) {
        case RadarMode::RadarOff: {

        } break;

        case RadarMode::RadarOn: {

        } break;

        case RadarMode::AnimationRadarOff: {
            if(animFrame >= NUM_STATIC_FRAMES-1) {
                currentRadarMode = RadarMode::RadarOff;
            } else {
                animCounter--;
                if(animCounter <= 0) {
                    animFrame++;
                    animCounter = NUM_STATIC_FRAME_TIME;
                }
            }
        } break;

        case RadarMode::AnimationRadarOn: {
            if(animFrame <= 0) {
                currentRadarMode = RadarMode::RadarOn;
            } else {
                animCounter--;
                if(animCounter <= 0) {
                    animFrame--;
                    animCounter = NUM_STATIC_FRAME_TIME;
                }
            }
        } break;
    }
}

void RadarView::switchRadarMode(bool bOn) {
    soundPlayer->playSound(Sound_RadarNoise);

    if(bOn == true) {
        if(pLocalHouse) soundPlayer->playVoice(RadarActivated,pLocalHouse->getHouseID());
        currentRadarMode = RadarMode::AnimationRadarOn;
    } else {
        if(pLocalHouse) soundPlayer->playVoice(RadarDeactivated,pLocalHouse->getHouseID());
        currentRadarMode = RadarMode::AnimationRadarOff;
    }
}

void RadarView::updateRadarSurface(int mapSizeX, int mapSizeY, const RadarScaleInfo& scaleInfo) {
    if(scaleInfo.offsetX != 0 || scaleInfo.offsetY != 0
       || scaleInfo.scaledWidth != RADARWIDTH || scaleInfo.scaledHeight != RADARHEIGHT) {
        SDL_FillRect(radarSurface.get(), nullptr, COLOR_BLACK);
    }

    sdl2::surface_lock lock{ radarSurface.get() };

    const SDL_PixelFormat* const fmt = radarSurface->format;
    const bool observing = currentGame->isObserving();
    const bool radarOn = (currentRadarMode == RadarMode::RadarOn) || (currentRadarMode == RadarMode::AnimationRadarOff);
    const int localTeam = pLocalHouse ? pLocalHouse->getTeamID() : -1;

    constexpr int kNumTerrainTypes = Terrain_WhiteSpiceBloom + 1;
    Uint32 terrainRaw[kNumTerrainTypes];
    Uint32 terrainMapped[kNumTerrainTypes];
    for(int t = 0; t < kNumTerrainTypes; ++t) {
        terrainRaw[t] = getColorByTerrainType(t);
        terrainMapped[t] = MapRGBA(fmt, terrainRaw[t]);
    }
    const Uint32 fallbackTerrainRaw = getColorByTerrainType(-1);
    const Uint32 fallbackTerrainMapped = MapRGBA(fmt, fallbackTerrainRaw);

    Uint32 houseRaw[NUM_HOUSES];
    Uint32 houseMapped[NUM_HOUSES];
    for(int h = 0; h < NUM_HOUSES; ++h) {
        houseRaw[h] = getHouseRadarColor(static_cast<HOUSETYPE>(h));
        houseMapped[h] = MapRGBA(fmt, houseRaw[h]);
    }
    const Uint32 blackMapped = MapRGBA(fmt, COLOR_BLACK);
    const Uint32 whiteMapped = MapRGBA(fmt, COLOR_WHITE);

    const int maxTileX = mapSizeX - 1;
    const int maxTileY = mapSizeY - 1;
    const float invScale = 1.0f / scaleInfo.scale;

    int tileXTable[RADARWIDTH];
    const int clampedWidth = std::min(scaleInfo.scaledWidth, static_cast<int>(RADARWIDTH));
    for(int pixelX = 0; pixelX < clampedWidth; ++pixelX) {
        tileXTable[pixelX] = std::clamp(static_cast<int>(pixelX * invScale), 0, maxTileX);
    }

    if(observing) {
        for(int pixelY = 0; pixelY < scaleInfo.scaledHeight; ++pixelY) {
            const int tileY = std::clamp(static_cast<int>(pixelY * invScale), 0, maxTileY);
            Uint32* p = reinterpret_cast<Uint32*>(reinterpret_cast<Uint8*>(radarSurface->pixels)
                                + (scaleInfo.offsetY + pixelY) * radarSurface->pitch)
                        + scaleInfo.offsetX;

            for(int pixelX = 0; pixelX < clampedWidth; ++pixelX, ++p) {
                const Tile* pTile = currentGameMap->getTile(tileXTable[pixelX], tileY);
                const ObjectBase* object = pTile->getObject();
                if(object == nullptr) {
                    const int type = pTile->getType();
                    *p = (type >= 0 && type < kNumTerrainTypes) ? terrainMapped[type] : fallbackTerrainMapped;
                } else if(object->getItemID() == Unit_Sandworm) {
                    *p = whiteMapped;
                } else {
                    const int ownerID = object->getOwner()->getHouseID();
                    *p = (ownerID >= 0 && ownerID < NUM_HOUSES) ? houseMapped[ownerID] : blackMapped;
                }
            }
        }
    } else {
        for(int pixelY = 0; pixelY < scaleInfo.scaledHeight; ++pixelY) {
            const int tileY = std::clamp(static_cast<int>(pixelY * invScale), 0, maxTileY);
            Uint32* p = reinterpret_cast<Uint32*>(reinterpret_cast<Uint8*>(radarSurface->pixels)
                                + (scaleInfo.offsetY + pixelY) * radarSurface->pitch)
                        + scaleInfo.offsetX;

            for(int pixelX = 0; pixelX < clampedWidth; ++pixelX, ++p) {
                Tile* pTile = currentGameMap->getTile(tileXTable[pixelX], tileY);
                if(!pTile->isExploredByTeam(localTeam) && !debug) {
                    *p = blackMapped;
                    continue;
                }
                if(pTile->isFoggedByTeam(localTeam) && radarOn) {
                    *p = MapRGBA(fmt, pTile->getFogColor());
                    continue;
                }
                const int type = pTile->getType();
                const Uint32 tRaw = (type >= 0 && type < kNumTerrainTypes) ? terrainRaw[type] : fallbackTerrainRaw;
                const Uint32 tMapped = (type >= 0 && type < kNumTerrainTypes) ? terrainMapped[type] : fallbackTerrainMapped;

                const ObjectBase* pObject = pTile->getObject();
                if(pObject != nullptr) {
                    Uint32 objRaw = COLOR_BLACK;
                    Uint32 objMapped = blackMapped;
                    if(pObject->getItemID() == Unit_Sandworm) {
                        objRaw = COLOR_WHITE;
                        objMapped = whiteMapped;
                    } else {
                        const int ownerHouseID = pObject->getOwner()->getHouseID();
                        if(ownerHouseID >= 0 && ownerHouseID < NUM_HOUSES) {
                            objRaw = houseRaw[ownerHouseID];
                            objMapped = houseMapped[ownerHouseID];
                        }
                    }

                    pTile->setFogColor(pObject->isAUnit() ? tRaw : objRaw);

                    if(!radarOn && !debug && (pObject->getOwner()->getTeamID() != localTeam)) {
                        *p = blackMapped;
                    } else {
                        *p = objMapped;
                    }
                    continue;
                }

                pTile->setFogColor(tRaw);
                *p = (!radarOn && !debug) ? blackMapped : tMapped;
            }
        }
    }

    // City Airplanes as crosses, five pixels wide, over the tile colours (Stefan,
    // 2026-11-24: "planes now appear to be invisible. can't see it on screen"). At Game Speed 2
    // a plane crosses a 960x600 view in about a third of a second; on the radar it is in sight
    // for its whole flight. As a tile colour it was one pixel in its house's colour, like any
    // unit, and on a map wider than 128 tiles the radar skips columns and rows, so it was not
    // drawn at all for part of its path. The cross keeps the owner's radar colour, as the tile
    // colours do (Stefan, 2026-11-29: "make the plane icons be the colour of the house that owns
    // them"). Drawing only: nothing here is read by the game.
    for(const AmbientAirplane* plane : AmbientAirplane::all()) {
        if(!radarShowsCityPlane(plane)) continue;
        const int ownerID = plane->getOwner()->getHouseID();
        const Uint32 planeColor = (ownerID >= 0 && ownerID < NUM_HOUSES) ? houseMapped[ownerID] : blackMapped;
        const int centreX = static_cast<int>(std::floor(plane->getRealX().toFloat() / TILESIZE * scaleInfo.scale));
        const int centreY = static_cast<int>(std::floor(plane->getRealY().toFloat() / TILESIZE * scaleInfo.scale));
        for(int arm = -2; arm <= 2; ++arm) {
            for(const auto [dx, dy] : {std::pair{arm, 0}, std::pair{0, arm}}) {
                const int x = centreX + dx, y = centreY + dy;
                if(x < 0 || y < 0 || x >= scaleInfo.scaledWidth || y >= scaleInfo.scaledHeight) continue;
                *(reinterpret_cast<Uint32*>(reinterpret_cast<Uint8*>(radarSurface->pixels)
                    + (scaleInfo.offsetY + y) * radarSurface->pitch) + scaleInfo.offsetX + x) = planeColor;
            }
        }
    }

    // Saboteurs as a five-pixel black square with a white inside and their owner's colour in the
    // middle, for a spectator only (Stefan, 2026-11-27: watching, he could not see Saboteurs at
    // all). As a tile colour a Saboteur was one pixel in its house's colour on its house's own
    // territory, often skipped on a map wider than 128 tiles. Drawing only.
    if(observing) {
        for(const UnitBase* unit : unitList) {
            if(unit->getItemID() != Unit_Saboteur || !unit->isActive()) continue;
            const int ownerID = unit->getOwner()->getHouseID();
            const Uint32 color = (ownerID >= 0 && ownerID < NUM_HOUSES) ? houseMapped[ownerID] : blackMapped;
            const int centreX = static_cast<int>(std::floor(unit->getRealX().toFloat() / TILESIZE * scaleInfo.scale));
            const int centreY = static_cast<int>(std::floor(unit->getRealY().toFloat() / TILESIZE * scaleInfo.scale));
            for(int dy = -2; dy <= 2; ++dy) {
                for(int dx = -2; dx <= 2; ++dx) {
                    const int x = centreX + dx, y = centreY + dy;
                    if(x < 0 || y < 0 || x >= scaleInfo.scaledWidth || y >= scaleInfo.scaledHeight) continue;
                    const int ring = std::max(std::abs(dx), std::abs(dy));
                    *(reinterpret_cast<Uint32*>(reinterpret_cast<Uint8*>(radarSurface->pixels)
                        + (scaleInfo.offsetY + y) * radarSurface->pitch) + scaleInfo.offsetX + x)
                        = ring == 2 ? blackMapped : ring == 1 ? whiteMapped : color;
                }
            }
        }
    }
}

bool RadarView::radarShowsCityPlane(const AmbientAirplane* plane) const {
    // The same plane the radar's tile colours would show (Tile::getRadarColor): every plane to an
    // observer, a house's own team's planes always, others only with the radar on, where its
    // team sees them and the ground below is explored and not fogged.
    if(currentGame->isObserving()) return true;
    if(pLocalHouse == nullptr) return false;
    const int team = pLocalHouse->getTeamID();
    if(plane->getOwner()->getTeamID() == team) return true;
    if(currentRadarMode != RadarMode::RadarOn && currentRadarMode != RadarMode::AnimationRadarOff) return false;
    const Coord at = plane->getLocation();
    if(!currentGameMap->tileExists(at)) return false;
    const Tile* tile = currentGameMap->getTile(at);
    return plane->isVisible(team) && (debug || (tile->isExploredByTeam(team) && !tile->isFoggedByTeam(team)));
}
