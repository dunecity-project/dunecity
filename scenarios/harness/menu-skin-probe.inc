#include <FileClasses/LoadSavePNG.h>
#include <misc/MenuPalette.h>
#include <misc/draw_util.h>

#include <dlfcn.h>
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
    SDL_Log("SCENARIO_PASS: menu_skin_modern");
    return MENU_QUIT_DEFAULT;
}
