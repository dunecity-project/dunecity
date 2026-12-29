/*
 *  This file is part of Dune Legacy / DuneCity.
 *
 *  Presentation-only 1993 Sega Mega Drive ("Dune: The Battle for Arrakis")
 *  graphics style support. Never affects simulation or network state.
 */

#ifndef DUNECITY_MEGADRIVE_GRAPHICS_H
#define DUNECITY_MEGADRIVE_GRAPHICS_H

#include <misc/Translation.h>
#include <Colors.h>
#include <DataTypes.h>
#include <mod/MegaDriveHack.h>
#include <misc/SDL2pp.h>

#include <algorithm>
#include <array>

inline constexpr int GRAPHICS_STYLE_CLASSIC = 0;
inline constexpr int GRAPHICS_STYLE_MEGADRIVE = 1;
inline constexpr int GRAPHICS_STYLE_DUNE2R = 2;
inline constexpr int GRAPHICS_STYLE_HIGHRES = 3;
inline constexpr int GRAPHICS_STYLE_SEGA_HIGHRES = 4;

inline constexpr bool isHighResGraphicsStyle(int value) {
    return value == GRAPHICS_STYLE_HIGHRES || value == GRAPHICS_STYLE_SEGA_HIGHRES;
}

inline constexpr bool usesMegaDriveSpritesStyle(int value) {
    return value == GRAPHICS_STYLE_MEGADRIVE || value == GRAPHICS_STYLE_SEGA_HIGHRES;
}

inline constexpr int validatedGraphicsStyle(int value, bool allowDune2R = true) {
    if(value == GRAPHICS_STYLE_MEGADRIVE) return GRAPHICS_STYLE_MEGADRIVE;
    if(value == GRAPHICS_STYLE_HIGHRES) return GRAPHICS_STYLE_HIGHRES;
    if(value == GRAPHICS_STYLE_SEGA_HIGHRES) return GRAPHICS_STYLE_SEGA_HIGHRES;
    if(allowDune2R && value == GRAPHICS_STYLE_DUNE2R) return GRAPHICS_STYLE_DUNE2R;
    return GRAPHICS_STYLE_CLASSIC;
}

inline constexpr int nextGraphicsStyle(int value, bool allowDune2R = true) {
    switch(validatedGraphicsStyle(value, allowDune2R)) {
        case GRAPHICS_STYLE_CLASSIC:      return GRAPHICS_STYLE_MEGADRIVE;
        case GRAPHICS_STYLE_MEGADRIVE:    return GRAPHICS_STYLE_HIGHRES;
        case GRAPHICS_STYLE_HIGHRES:      return GRAPHICS_STYLE_SEGA_HIGHRES;
        case GRAPHICS_STYLE_SEGA_HIGHRES: return allowDune2R ? GRAPHICS_STYLE_DUNE2R : GRAPHICS_STYLE_CLASSIC;
        case GRAPHICS_STYLE_DUNE2R:       return GRAPHICS_STYLE_CLASSIC;
        default:                          return GRAPHICS_STYLE_CLASSIC;
    }
}

inline const char* graphicsStyleName(int value) {
    switch(validatedGraphicsStyle(value)) {
        case GRAPHICS_STYLE_MEGADRIVE:    return N_("Mega Drive");
        case GRAPHICS_STYLE_HIGHRES:      return N_("High Res");
        case GRAPHICS_STYLE_SEGA_HIGHRES: return N_("Sega High Res");
        case GRAPHICS_STYLE_DUNE2R:       return N_("Dune 2R");
        default:                          return N_("Classic");
    }
}

namespace MegaDriveGraphics {

// Exact 3-shade Sega Mega Drive house color ramps (highlight, mid, shadow)
// read directly from the ROM's battlefield CRAM tables (0x25F42..0x26042, slots 13, 14, 15).
inline constexpr std::array<SDL_Color, 3> houseRamp(int house) {
    switch(house) {
        case HOUSE_HARKONNEN:
            return {{{255,  72,   0, 255}, {182,   0,   0, 255}, { 36,   0,   0, 255}}}; // 0x004E, 0x000A, 0x0002
        case HOUSE_ATREIDES:
            return {{{  0, 145, 255, 255}, {  0,  72, 218, 255}, {  0,   0,  72, 255}}}; // 0x0E80, 0x0C40, 0x0400
        case HOUSE_ORDOS:
            return {{{  0, 218,   0, 255}, {  0, 145,   0, 255}, {  0,  36,   0, 255}}}; // 0x00C0, 0x0080, 0x0020
        case HOUSE_FREMEN:
            return {{{255, 255,   0, 255}, {182, 182,   0, 255}, { 36,  36,   0, 255}}}; // 0x00EE, 0x00AA, 0x0022
        case HOUSE_SARDAUKAR:
            return {{{182,  72, 255, 255}, {109,   0, 145, 255}, { 36,   0,  72, 255}}}; // 0x0E4A, 0x0806, 0x0402
        case HOUSE_MERCENARY:
            return {{{255, 218, 109, 255}, {218, 145,   0, 255}, { 72,  36,   0, 255}}};
        default:
            return {{{218, 218, 218, 255}, {145, 145, 145, 255}, { 36,  36,  36, 255}}};
    }
}

/// The same tables of the other hacks, where they have colours of their own.
inline constexpr std::array<SDL_Color, 3> houseRamp(int house, MegaDriveHack hack) {
    if(hack != MegaDriveHack::FullVersion && hack != MegaDriveHack::TournamentEdition) return houseRamp(house);
    const bool tournament = hack == MegaDriveHack::TournamentEdition;
    switch(house) {
        case HOUSE_HARKONNEN:
            if(tournament) return {{{255, 182,   0, 255}, {182,   0,   0, 255}, { 36,   0,   0, 255}}};
            return {{{255, 145,  36, 255}, {182,   0,   0, 255}, { 72,   0,   0, 255}}};
        case HOUSE_ATREIDES:
            return {{{  0, 255, 255, 255}, {  0,  72, 218, 255}, {  0,   0,  36, 255}}};
        case HOUSE_ORDOS:
            return {{{218, 255,   0, 255}, {  0, 182,   0, 255}, {  0,  36,   0, 255}}};
        case HOUSE_FREMEN:
            if(tournament) return {{{255, 218,  72, 255}, {182, 145,   0, 255}, { 36,  36,   0, 255}}};
            return {{{218, 145,  72, 255}, {145,  72,   0, 255}, { 72,   0,   0, 255}}};
        case HOUSE_SARDAUKAR:
            return {{{145,   0, 218, 255}, { 72,   0, 145, 255}, { 36,   0,  36, 255}}};
        default:
            return houseRamp(house);
    }
}

// Live 6-bar swatch preview for Settings > Graphics:
// Sand | Rock | Spice | Atreides | Harkonnen | Ordos.
inline sdl2::surface_ptr createPreviewSwatchSurface(int width, int height, int graphicsStyle) {
    auto surface = sdl2::surface_ptr{
        SDL_CreateRGBSurface(0, width, height, 32, RMASK, GMASK, BMASK, AMASK)
    };
    if(!surface) return nullptr;

    const int style = validatedGraphicsStyle(graphicsStyle);
    const std::array<Uint32, 6> swatches = (style == GRAPHICS_STYLE_MEGADRIVE)
        ? std::array<Uint32, 6>{{
            COLOR_RGB(218, 182, 109), // Real MD pale desert sand
            COLOR_RGB( 72,  72,  36), // Real MD olive-khaki crag rock
            COLOR_RGB(182,  36,   0), // Real MD crimson spice
            COLOR_RGB(  0,  72, 218), // Real MD Atreides blue
            COLOR_RGB(182,   0,   0), // Real MD Harkonnen red
            COLOR_RGB(  0, 182,   0), // Real MD Ordos green
        }}
        : (style == GRAPHICS_STYLE_HIGHRES)
        ? std::array<Uint32, 6>{{
            COLOR_RGB(224, 178, 114), // High Res sunlit Arrakis sand
            COLOR_RGB(108,  92,  76), // High Res beveled sandstone rock
            COLOR_RGB(218,  98,  30), // High Res rich melange spice
            COLOR_RGB( 52, 134, 232), // High Res Atreides cobalt
            COLOR_RGB(214,  44,  38), // High Res Harkonnen crimson
            COLOR_RGB( 46, 192, 116), // High Res Ordos emerald
        }}
        : (style == GRAPHICS_STYLE_SEGA_HIGHRES)
        ? std::array<Uint32, 6>{{
            COLOR_RGB(224, 178, 114), // High Res sunlit Arrakis sand
            COLOR_RGB(108,  92,  76), // High Res beveled sandstone rock
            COLOR_RGB(218,  98,  30), // High Res rich melange spice
            COLOR_RGB(  0,  72, 218), // Real MD Atreides blue
            COLOR_RGB(182,   0,   0), // Real MD Harkonnen red
            COLOR_RGB(  0, 182,   0), // Real MD Ordos green
        }}
        : (style == GRAPHICS_STYLE_DUNE2R)
        ? std::array<Uint32, 6>{{
            COLOR_RGB(206, 166, 108), // Dune 2R HD desert sand
            COLOR_RGB( 92,  86,  76), // Dune 2R HD gravel rock
            COLOR_RGB(214, 114,  34), // Dune 2R HD spice
            COLOR_RGB( 46, 128, 224), // Dune 2R Atreides blue
            COLOR_RGB(210,  42,  36), // Dune 2R Harkonnen crimson
            COLOR_RGB( 58, 188,  96), // Dune 2R Ordos emerald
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
