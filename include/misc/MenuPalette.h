#ifndef DUNECITY_MENU_PALETTE_H
#define DUNECITY_MENU_PALETTE_H

#include <misc/Translation.h>
#include <Colors.h>
#include <array>
#include <cmath>

inline constexpr int validatedMenuPalette(int value) {
    return value == 1 ? 1 : 0;
}

// Keep saved IDs stable. The first entry is also the fallback for retired IDs.
struct UISkinChoice {
    int id;
    const char* name;
    const char* switchLabel;
};
inline constexpr std::array<UISkinChoice, 3> uiSkins{{
    {0, N_("Modern"), N_("Switch to Modern")},
    {3, N_("Classic"), N_("Switch to Classic")},
    {2, N_("Dune Legacy Classic"), N_("Switch to Dune Legacy Classic")},
}};

inline constexpr std::size_t uiSkinIndex(int value) {
    for(std::size_t i = 0; i < uiSkins.size(); ++i)
        if(uiSkins[i].id == value) return i;
    return 0;
}

inline constexpr int validatedUISkin(int value) {
    return uiSkins[uiSkinIndex(value)].id;
}

namespace MenuTheme {
struct Theme {
    Uint32 background;
    Uint32 control;
    Uint32 pressed;
    Uint32 border;
    Uint32 accent;
    Uint32 text;
    Uint32 muted;
    Uint32 edgeLight;
    Uint32 edgeDark;
};

inline constexpr Theme themeForUISkin(int value) {
    if(validatedUISkin(value) == 2)
        return Theme{COLOR_RGB(207,157,47), COLOR_RGB(230,183,68), COLOR_RGB(220,169,44),
                     COLOR_RGB(112,70,13), COLOR_RGB(100,37,0), COLOR_RGB(100,37,0),
                     COLOR_RGB(105,69,21), COLOR_RGB(255,220,128), COLOR_RGB(133,85,18)};
    if(validatedUISkin(value) == 3)
        return Theme{COLOR_RGB(12,12,16), COLOR_RGB(55,55,64), COLOR_RGB(29,29,36),
                     COLOR_RGB(116,116,128), COLOR_RGB(255,224,92), COLOR_RGB(255,204,116),
                     COLOR_RGB(201,195,182), COLOR_RGB(157,157,169), COLOR_RGB(9,9,14)};
    return Theme{COLOR_RGB(20,15,12), COLOR_RGB(47,29,19), COLOR_RGB(94,49,21),
                 COLOR_RGB(212,156,96), COLOR_RGB(255,208,139), COLOR_RGB(255,242,208),
                 COLOR_RGB(195,175,160), COLOR_RGB(137,92,55), COLOR_RGB(25,14,9)};
}

// Keep these names available to menu/HUD consumers that draw outside GUIStyle.
// DuneStyle captures its own Theme so preview instances never change live colors.
inline int uiSkin = uiSkins.front().id;
inline constexpr Theme defaultTheme = themeForUISkin(uiSkins.front().id);
inline Uint32 background = defaultTheme.background;
inline Uint32 control = defaultTheme.control;
inline Uint32 pressed = defaultTheme.pressed;
inline Uint32 border = defaultTheme.border;
inline Uint32 accent = defaultTheme.accent;
inline Uint32 text = defaultTheme.text;
inline Uint32 muted = defaultTheme.muted;
inline Uint32 edgeLight = defaultTheme.edgeLight;
inline Uint32 edgeDark = defaultTheme.edgeDark;

inline void setUISkin(int value) {
    uiSkin = validatedUISkin(value);
    const auto theme = themeForUISkin(uiSkin);
    background = theme.background;
    control = theme.control;
    pressed = theme.pressed;
    border = theme.border;
    accent = theme.accent;
    text = theme.text;
    muted = theme.muted;
    edgeLight = theme.edgeLight;
    edgeDark = theme.edgeDark;
}

inline constexpr bool isCinematic(int value = uiSkin) {
    return value == 0;
}

inline constexpr bool isDesertUISkin(int value = uiSkin) {
    return validatedUISkin(value) == 2;
}

inline constexpr bool isClassic(int value = uiSkin) {
    return validatedUISkin(value) == 3;
}

inline double textLuminance(Uint32 color) {
    const auto channels = RGBA2SDL(color);
    const auto linear = [](Uint8 channel) {
        const double value = channel / 255.0;
        return value <= 0.04045 ? value / 12.92 : std::pow((value+0.055)/1.055, 2.4);
    };
    return 0.2126*linear(channels.r) + 0.7152*linear(channels.g) + 0.0722*linear(channels.b);
}

inline double textContrast(Uint32 foreground, Uint32 backgroundColor) {
    const double first = textLuminance(foreground);
    const double second = textLuminance(backgroundColor);
    return first > second ? (first+0.05)/(second+0.05) : (second+0.05)/(first+0.05);
}

// Preserve faction hues while keeping labels readable on the selected surface.
inline Uint32 readableText(Uint32 color, int skin = uiSkin) {
    auto c=RGBA2SDL(color);
    const int brightness = 299*c.r+587*c.g+114*c.b;
    if(isDesertUISkin(skin)) {
        const auto classic = themeForUISkin(skin);
        for(int attempt = 0; attempt < 16; ++attempt) {
            const auto candidate = COLOR_RGBA(c.r, c.g, c.b, c.a);
            if(textContrast(candidate, classic.background) >= 4.5
                && textContrast(candidate, classic.control) >= 4.5
                && textContrast(candidate, classic.pressed) >= 4.5) return candidate;
            c.r = (c.r*4)/5;
            c.g = (c.g*4)/5;
            c.b = (c.b*4)/5;
        }
        return COLOR_RGBA(0, 0, 0, c.a);
    } else if(brightness < 150000) {
        return COLOR_RGB((c.r+255)/2,(c.g+255)/2,(c.b+255)/2);
    }
    return color;
}
}

struct MenuPalette {
    Uint32 foreground;
    Uint32 shadow;
};

inline constexpr MenuPalette menuPalette(int value, int skin = MenuTheme::uiSkin) {
    return MenuTheme::isDesertUISkin(skin)
        ? MenuPalette{validatedMenuPalette(value) == 1 ? COLOR_RGB(20,12,0)
                                                     : MenuTheme::themeForUISkin(skin).text,
                      COLOR_RGB(255,225,144)}
        : MenuPalette{validatedMenuPalette(value) == 1 ? COLOR_WHITE
                                                     : MenuTheme::themeForUISkin(skin).text,
                      MenuTheme::isClassic(skin) ? COLOR_BLACK : COLOR_TRANSPARENT};
}

inline constexpr MenuPalette buttonPalette(int value, int skin = MenuTheme::uiSkin,
                                           bool pressed = false) {
    // Dune Legacy Classic's brighter sandy alloy supports lighter copper lettering.
    // Body text stays darker for the original FAME backdrop; this palette is
    // only used on textured controls, whose grain has a contrast-safe floor.
    if(MenuTheme::isDesertUISkin(skin))
        return MenuPalette{validatedMenuPalette(value) == 1 ? COLOR_RGB(20,12,0)
                           : pressed ? COLOR_RGB(100,37,0) : COLOR_RGB(116,48,6),
                           COLOR_RGB(255,225,144)};
    if(MenuTheme::isClassic(skin) && !validatedMenuPalette(value))
        return {pressed ? COLOR_WHITE : COLOR_RGB(255,159,83), COLOR_BLACK};
    return menuPalette(value, skin);
}

#endif
