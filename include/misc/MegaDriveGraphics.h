/*
 *  This file is part of Dune Legacy / DuneCity.
 *
 *  Presentation-only Sega Mega Drive ("Dune: The Battle for Arrakis", 1993)
 *  9-bit VDP palette style. Never affects simulation or network state.
 */

#ifndef DUNECITY_MEGADRIVE_GRAPHICS_H
#define DUNECITY_MEGADRIVE_GRAPHICS_H

#include <Colors.h>
#include <FileClasses/Palette.h>
#include <misc/SDL2pp.h>

#include <algorithm>
#include <array>
#include <cmath>

inline constexpr int GRAPHICS_STYLE_CLASSIC = 0;
inline constexpr int GRAPHICS_STYLE_MEGADRIVE = 1;

inline constexpr int validatedGraphicsStyle(int value) {
    return value == GRAPHICS_STYLE_MEGADRIVE ? GRAPHICS_STYLE_MEGADRIVE : GRAPHICS_STYLE_CLASSIC;
}

namespace MegaDriveGraphics {

// Sega Mega Drive YM7101 VDP 3-bit-per-channel DAC output levels (9-bit RGB).
inline constexpr std::array<Uint8, 8> kVdpLevels{{ 0, 36, 73, 109, 146, 182, 219, 255 }};

inline constexpr Uint8 quantizeChannel(int value) {
    const int clamped = value < 0 ? 0 : (value > 255 ? 255 : value);
    const int step = (clamped * 7 + 127) / 255;
    return kVdpLevels[static_cast<std::size_t>(step)];
}

inline SDL_Color quantizeColor(SDL_Color c) {
    // Subtle 16-bit console contrast and saturation lift before 9-bit VDP quantization.
    const float r = static_cast<float>(c.r);
    const float g = static_cast<float>(c.g);
    const float b = static_cast<float>(c.b);
    const float luma = 0.299f * r + 0.587f * g + 0.114f * b;

    constexpr float kSat = 1.14f;
    constexpr float kContrast = 1.08f;

    const float sr = (luma + (r - luma) * kSat - 128.0f) * kContrast + 128.0f;
    const float sg = (luma + (g - luma) * kSat - 128.0f) * kContrast + 128.0f;
    const float sb = (luma + (b - luma) * kSat - 128.0f) * kContrast + 128.0f;

    return SDL_Color{
        quantizeChannel(static_cast<int>(std::lround(sr))),
        quantizeChannel(static_cast<int>(std::lround(sg))),
        quantizeChannel(static_cast<int>(std::lround(sb))),
        c.a
    };
}

inline bool isProtectedIndex(int idx) {
    return idx == PALCOLOR_TRANSPARENT
        || idx == PALCOLOR_BLACK
        || idx == PALCOLOR_WHITE
        || idx == PALCOLOR_WINDTRAP_COLORCYCLE
        || idx == PALCOLOR_UI_COLORCYCLE;
}

// Quantize a custom palette (e.g. Tornie Custom_IBM.PAL) to Mega Drive 9-bit VDP levels
// without overriding its custom house ramp assignments.
inline void applyQuantizeOnly(Palette& pal) {
    const int n = pal.getNumColors();
    for(int i = 0; i < n; ++i) {
        if(isProtectedIndex(i)) continue;
        SDL_Color q = quantizeColor(pal[i]);
        q.a = 255;
        pal[i] = q;
    }
}

// Transform IBM.PAL into the 1993 Sega Mega Drive "Dune: The Battle for Arrakis" palette:
// - 9-bit VDP DAC quantization across the board
// - Bright golden-ochre desert sand & dunes
// - Cool steel-slate rock, concrete slabs & metallic structures
// - Vivid burnt-orange / crimson-rust spice fields
// - High-contrast 16-bit primary house color ramps
inline void applyToPalette(Palette& pal) {
    if(pal.getNumColors() < 256) return;

    // 1. Baseline 9-bit VDP pass across all non-protected indices.
    applyQuantizeOnly(pal);

    auto setColor = [&](int idx, Uint8 r, Uint8 g, Uint8 b) {
        pal[idx] = SDL_Color{ r, g, b, 255 };
    };

    auto setRamp = [&](int startIdx, const std::initializer_list<SDL_Color>& colors) {
        int i = startIdx;
        for(const SDL_Color& c : colors) {
            pal[i++] = c;
        }
    };

    // 2. Rock, concrete slabs & walls (IBM.PAL 16-31, 122): cool steel-slate & charcoal.
    setRamp(16, {
        {255, 255, 255, 255}, // 16
        {219, 219, 255, 255}, // 17
        {219, 219, 219, 255}, // 18
        {182, 182, 219, 255}, // 19
        {182, 182, 219, 255}, // 20 wall highlight
        {182, 182, 182, 255}, // 21
        {146, 146, 182, 255}, // 22 concrete bright
        {146, 146, 182, 255}, // 23
        {146, 146, 146, 255}, // 24 concrete mid
        {109, 109, 146, 255}, // 25
        {109, 109, 146, 255}, // 26 rock/slab mid-slate
        {109, 109, 109, 255}, // 27
        { 73,  73, 109, 255}, // 28 primary rock plateau
        { 73,  73, 109, 255}, // 29
        { 73,  73,  73, 255}, // 30 dark rock shadow
        { 36,  36,  73, 255}, // 31 deep slate shadow
    });
    setColor(122, 36, 36, 36);

    // 3. Desert sand & dunes (IBM.PAL 84, 85-94, 101-104): bright golden-ochre Arrakis desert.
    setColor(84,  219, 182,  73); // bright sand highlight
    setRamp(85, {
        {255, 219, 146, 255}, // 85 brightest sand
        {255, 219, 109, 255}, // 86
        {255, 182, 109, 255}, // 87
        {255, 182,  73, 255}, // 88 dune crest
        {219, 182,  73, 255}, // 89 upper sand
        {219, 146,  73, 255}, // 90 primary desert sand
        {182, 146,  36, 255}, // 91 dune mid-shadow
        {182, 109,  36, 255}, // 92 dune shadow
        {146, 109,  36, 255}, // 93 deep dune shadow
        {146,  73,  36, 255}, // 94 rock-sand edge
    });
    setRamp(101, {
        {219, 146,  73, 255}, // 101
        {219, 146,  36, 255}, // 102
        {219, 146,  36, 255}, // 103
        {182, 146,  36, 255}, // 104 primary sand grain
    });

    // 4. Mountains & rock cliffs (IBM.PAL 95-100, 59): dark basalt & iron crags.
    setRamp(95, {
        {109,  73,  73, 255}, // 95 PALCOLOR_BROWN / cliff highlight
        {109,  73,  36, 255}, // 96 rock-sand border
        { 73,  73,  73, 255}, // 97 mountain face
        { 73,  36,  36, 255}, // 98 mountain ridge shadow
        { 36,  36,  73, 255}, // 99 deep mountain crag
        { 36,  36,  36, 255}, // 100
    });
    setColor(59, 36, 0, 36);

    // 5. Sidebar marble & top message-bar sandstone ramp (IBM.PAL 105-116).
    // Keep this smooth golden-ochre in 9-bit VDP steps so FAME.CPS/SCREEN.CPS
    // sidebar backgrounds and message-bar text stay clean and high-contrast.
    setRamp(105, {
        {255, 219, 109, 255}, // 105 PALCOLOR_DESERTSAND
        {255, 219, 109, 255}, // 106
        {255, 219,  73, 255}, // 107
        {255, 182,  73, 255}, // 108
        {255, 182,  73, 255}, // 109
        {255, 182,  36, 255}, // 110
        {219, 182,  36, 255}, // 111 PALCOLOR_SPICE (sidebar stone mid)
        {219, 146,  36, 255}, // 112
        {219, 146,  36, 255}, // 113
        {182, 146,  36, 255}, // 114
        {182, 109,   0, 255}, // 115
        {146, 109,   0, 255}, // 116 PALCOLOR_THICKSPICE (sidebar stone shadow)
    });

    // 6. Spice & thick spice terrain tiles (IBM.PAL 215-220): vivid burnt-orange to crimson-rust.
    setRamp(215, {
        {255, 109,  36, 255}, // 215
        {219, 109,  36, 255}, // 216 light spice rim
        {219,  73,   0, 255}, // 217 primary spice
        {182,  36,   0, 255}, // 218 primary thick spice
        {146,  36,   0, 255}, // 219 deep spice
        {109,   0,   0, 255}, // 220 darkest spice core
    });

    // 7. Building steel plating & industrial metal (IBM.PAL 126-134, 233-237).
    setColor(126, 219, 219, 255);
    setColor(127, 255, 255, 255);
    setRamp(128, {
        {182, 182, 219, 255}, // 128 PALCOLOR_NEUTRAL
        {146, 146, 182, 255}, // 129
        {109, 146, 182, 255}, // 130 steel sheen
        { 73, 109, 146, 255}, // 131
        { 73,  73, 109, 255}, // 132
        { 36,  36,  73, 255}, // 133 PALCOLOR_GREY
        {  0,  36,  73, 255}, // 134
    });
    setRamp(233, {
        {182, 182, 219, 255}, // 233
        {109, 146, 182, 255}, // 234
        { 73,  73, 146, 255}, // 235
        { 36,  36, 109, 255}, // 236
        {  0,   0,  73, 255}, // 237
    });

    // 8. House color ramps: punchy 16-bit Sega Mega Drive primaries (7 steps each).
    // Harkonnen (crimson-scarlet)
    setRamp(PALCOLOR_HARKONNEN, {
        {255,  36,  36, 255},
        {219,   0,   0, 255},
        {182,   0,   0, 255},
        {146,   0,   0, 255},
        {109,   0,   0, 255},
        { 73,   0,   0, 255},
        { 36,   0,   0, 255},
    });
    // Atreides (bright royal cobalt)
    setRamp(PALCOLOR_ATREIDES, {
        { 73, 146, 255, 255},
        { 36, 109, 255, 255},
        { 36,  73, 219, 255},
        {  0,  73, 182, 255},
        {  0,  36, 146, 255},
        {  0,  36, 109, 255},
        {  0,   0,  73, 255},
    });
    // Ordos (vivid emerald-jade)
    setRamp(PALCOLOR_ORDOS, {
        { 73, 255, 109, 255},
        { 36, 219,  73, 255},
        { 36, 182,  73, 255},
        {  0, 146,  36, 255},
        {  0, 109,  36, 255},
        {  0,  73,  36, 255},
        {  0,  36,   0, 255},
    });
    // Fremen (warm amber-tangerine)
    setRamp(PALCOLOR_FREMEN, {
        {255, 146,  36, 255},
        {219, 109,   0, 255},
        {182,  73,   0, 255},
        {146,  73,   0, 255},
        {109,  36,   0, 255},
        { 73,  36,   0, 255},
        { 36,   0,   0, 255},
    });
    // Sardaukar (vivid electric violet)
    setRamp(PALCOLOR_SARDAUKAR, {
        {255, 109, 255, 255},
        {219,  73, 219, 255},
        {182,  36, 182, 255},
        {146,  36, 146, 255},
        {109,   0, 109, 255},
        { 73,   0,  73, 255},
        { 36,   0,  36, 255},
    });
    // Mercenary (bright gold-yellow)
    setRamp(PALCOLOR_MERCENARY, {
        {255, 219,   0, 255},
        {219, 182,   0, 255},
        {182, 146,   0, 255},
        {146, 109,   0, 255},
        {109,  73,   0, 255},
        { 73,  36,   0, 255},
        { 36,  36,   0, 255},
    });

    // Keep exact black and white crisp for fonts and borders.
    pal[PALCOLOR_BLACK] = SDL_Color{ 0, 0, 0, 255 };
    pal[PALCOLOR_WHITE] = SDL_Color{ 255, 255, 255, 255 };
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
            COLOR_RGB(219, 146,  73), // Golden sand
            COLOR_RGB( 73,  73, 109), // Slate rock
            COLOR_RGB(219,  73,   0), // Burnt-orange spice
            COLOR_RGB( 36, 109, 255), // Atreides cobalt
            COLOR_RGB(219,   0,   0), // Harkonnen crimson
            COLOR_RGB( 36, 219,  73), // Ordos emerald
        }}
        : std::array<Uint32, 6>{{
            COLOR_RGB(180, 120,  56), // PC DOS sand
            COLOR_RGB( 80,  80,  60), // PC DOS rock
            COLOR_RGB(184,  92,  32), // PC DOS spice
            COLOR_RGB( 52,  84, 180), // Atreides blue
            COLOR_RGB(180,   0,   0), // Harkonnen red
            COLOR_RGB( 56, 180,  56), // Ordos green
        }};

    // 1px dark border around 6 evenly-divided vertical color bars.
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
