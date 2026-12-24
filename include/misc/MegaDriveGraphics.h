/*
 *  This file is part of Dune Legacy / DuneCity.
 *
 *  Presentation-only 1993 Sega Mega Drive ("Dune: The Battle for Arrakis")
 *  graphics style support. Never affects simulation or network state.
 */

#ifndef DUNECITY_MEGADRIVE_GRAPHICS_H
#define DUNECITY_MEGADRIVE_GRAPHICS_H

#include <Colors.h>
#include <DataTypes.h>
#include <misc/SDL2pp.h>

#include <algorithm>
#include <array>

inline constexpr int GRAPHICS_STYLE_CLASSIC = 0;
inline constexpr int GRAPHICS_STYLE_MEGADRIVE = 1;

inline constexpr int validatedGraphicsStyle(int value) {
    return value == GRAPHICS_STYLE_MEGADRIVE ? GRAPHICS_STYLE_MEGADRIVE : GRAPHICS_STYLE_CLASSIC;
}

namespace MegaDriveGraphics {

// Exact 3-shade Sega Mega Drive house color ramps (highlight, mid, shadow)
// matching the 1993 ROM's battlefield CRAM slots 13, 14, 15.
inline constexpr std::array<SDL_Color, 3> houseRamp(int house) {
    switch(house) {
        case HOUSE_HARKONNEN:
            return {{{255, 182,   0, 255}, {182,   0,   0, 255}, { 36,   0,   0, 255}}};
        case HOUSE_ATREIDES:
            return {{{  0, 255, 255, 255}, {  0,  72, 218, 255}, {  0,   0,  36, 255}}};
        case HOUSE_ORDOS:
            return {{{218, 255,   0, 255}, {  0, 182,   0, 255}, {  0,  36,   0, 255}}};
        case HOUSE_FREMEN:
            return {{{255, 218, 109, 255}, {218, 109,   0, 255}, { 72,  36,   0, 255}}};
        case HOUSE_SARDAUKAR:
            return {{{145,   0, 218, 255}, { 72,   0, 145, 255}, { 36,   0,  36, 255}}};
        case HOUSE_MERCENARY:
            return {{{255, 255, 109, 255}, {218, 182,   0, 255}, {109,  72,   0, 255}}};
        default:
            return {{{218, 218, 218, 255}, {145, 145, 145, 255}, { 36,  36,  36, 255}}};
    }
}

// Live 6-bar swatch preview for Settings > Graphics:
// Sand | Rock | Spice | Atreides | Harkonnen | Ordos.
inline sdl2::surface_ptr createPreviewSwatchSurface(int width, int height, int graphicsStyle) {
    auto surface = sdl2::surface_ptr{
        SDL_CreateRGBSurface(0, width, height, 32, RMASK, GMASK, BMASK, AMASK)
    };
    if(!surface) return nullptr;

    const bool md = validatedGraphicsStyle(graphicsStyle) == GRAPHICS_STYLE_MEGADRIVE;
    const std::array<Uint32, 6> swatches = md
        ? std::array<Uint32, 6>{{
            COLOR_RGB(218, 182, 109), // Real MD pale desert sand
            COLOR_RGB( 72,  72,  36), // Real MD olive-khaki crag rock
            COLOR_RGB(182,  36,   0), // Real MD crimson spice
            COLOR_RGB(  0,  72, 218), // Real MD Atreides blue
            COLOR_RGB(182,   0,   0), // Real MD Harkonnen red
            COLOR_RGB(  0, 182,   0), // Real MD Ordos green
        }}
        : std::array<Uint32, 6>{{
            COLOR_RGB(180, 120,  56), // PC DOS sand
            COLOR_RGB( 80,  80,  60), // PC DOS rock
            COLOR_RGB(184,  92,  32), // PC DOS spice
            COLOR_RGB( 52,  84, 180), // Atreides blue
            COLOR_RGB(180,   0,   0), // Harkonnen red
            COLOR_RGB( 56, 180,  56), // Ordos green
        }};

    SDL_FillRect(surface.get(), nullptr, MapRGBA(surface->format, COLOR_RGB(24, 24, 28)));
    const int innerW = std::max(1, width - 2);
    const int innerH = std::max(1, height - 2);
    for(int i = 0; i < 6; ++i) {
        const int x0 = 1 + (i * innerW) / 6;
        const int x1 = 1 + ((i + 1) * innerW) / 6;
        SDL_Rect bar{ x0, 1, std::max(1, x1 - x0), innerH };
        SDL_FillRect(surface.get(), &bar, MapRGBA(surface->format, swatches[static_cast<std::size_t>(i)]));
    }
    return surface;
}

} // namespace MegaDriveGraphics

#endif // DUNECITY_MEGADRIVE_GRAPHICS_H
