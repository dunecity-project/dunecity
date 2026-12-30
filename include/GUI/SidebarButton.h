#ifndef DUNECITY_SIDEBAR_BUTTON_H
#define DUNECITY_SIDEBAR_BUTTON_H

#include <Definitions.h>
#include <FileClasses/FontManager.h>
#include <GUI/Button.h>
#include <globals.h>
#include <misc/draw_util.h>
#include <misc/MenuPalette.h>
#include <misc/MobilePlatform.h>
#include <misc/SidebarIcons.h>

#include <algorithm>
#include <string>

/// The one grid the sidebar's buttons stand in, so that every group of them lines up.
namespace SidebarGrid {
constexpr int kWidth = SIDEBARWIDTH - 25;
constexpr int kGap = 3;
constexpr int kGroupGap = 7;        ///< between two groups of buttons
constexpr int kIconRow = 35;        ///< an icon over its caption
constexpr int kStanceRow = 23;      ///< a caption alone
constexpr int kPictureRow = 47;     ///< a picture over its caption
constexpr int kFlatPictureRow = 35; ///< a picture with the caption across it
#ifdef DUNECITY_MOBILE
constexpr int kBareIconRow = 36;    ///< an icon without a caption: a fingertip
constexpr int kBareIconColumns = 3;
#else
constexpr int kBareIconRow = 27;
constexpr int kBareIconColumns = 4;
#endif

constexpr int columnWidth(int columns) { return (kWidth - (columns - 1) * kGap) / columns; }
/// Height of a group of count buttons, without the gap below it.
constexpr int height(int count, int columns, int row) {
    const int rows = (count + columns - 1) / columns;
    return rows > 0 ? rows * (row + kGap) - kGap : 0;
}
constexpr SDL_Rect cell(int index, int columns, int row) {
    return SDL_Rect{(index % columns) * (columnWidth(columns) + kGap), (index / columns) * (row + kGap), columnWidth(columns), row};
}
}

/**
    A button of the top bar or the sidebar. What it shows says what it does:
      - a picture of a building or unit selects that building or unit,
      - an icon with a caption is a tool, an order or a view,
      - a caption alone is a unit's stance.
    Captions keep the size they are given: neighbours that belong together share one
    (commonFontSize), so no button shouts louder than the next because its word is shorter.
*/
class SidebarButton : public Button {
public:
    enum class Layout {
        IconAbove,      ///< icon with the caption under it
        IconBeside,     ///< icon with the caption to its right
        IconRow,        ///< the same from the left edge, so rows under each other line up
        IconOnly,
        CaptionOnly,
        PictureAbove,   ///< item picture with the caption under it
        PictureOverlay, ///< item picture with the caption across its lower edge
        PictureOnly
    };

    static constexpr int kFontSize = 12;
    static constexpr int kSmallestFontSize = 9;

    SidebarButton() { enableResizing(true, true); }

    void setIcon(SidebarIcons::Icon newIcon) { change(icon, newIcon); }
    void setCaption(const std::string& text) { change(caption, text); }
    const std::string& getCaption() const { return caption; }
    void setLayout(Layout newLayout) { change(layout, newLayout); }
    void setFontSize(int size) { change(fontSize, size); }
    /// A count in the picture's corner; empty for none.
    void setBadge(const std::string& text) {
        if(badge == text) return;
        badge = text;
        badgeTexture.reset();
    }
    /// The item's picture, owned by the graphics manager.
    void setPicture(SDL_Texture* texture) { picture = texture; }
    /// Red: this button destroys or abandons something.
    void setDanger(bool isDanger) { change(danger, isDanger); }
    /// A bar along the upper edge while the button's work is running; 0 to 1, negative for none.
    void setProgress(float fraction) { progress = fraction; }

    Point getMinimumSize() const override { return Point(16, 16); }
    void resize(Point newSize) override { resize(newSize.x, newSize.y); }
    void resize(Uint32 width, Uint32 height) override {
        if(getSize() == Point(width, height)) return;
        invalidateTextures();
        Button::resize(width, height);
    }

    /// The caption width this button leaves beside its frame and icon.
    int captionSpace(int width) const {
        return width - 6 - (layout == Layout::IconBeside || layout == Layout::IconRow ? iconSize(getSize().y) + 4 : 0);
    }

    static int captionWidth(const std::string& text, int size) { return pFontManager->getTextWidth(text, size); }

    /// The largest size every caption of the group fits its button of this width at.
    template<class Buttons>
    static int commonFontSize(const Buttons& buttons, int width) {
        int size = kFontSize;
        for(const SidebarButton* button : buttons)
            while(size > kSmallestFontSize && captionWidth(button->caption, size) > button->captionSpace(width)) --size;
        return size;
    }

    void draw(Point position) override {
        if(!isVisible()) return;
        Button::draw(position);
        if(showsPicture() && picture) {
            const int captionRoom = layout == Layout::PictureAbove ? (captionBreak(captionSpace(getSize().x)) ? 2 : 1) * captionHeight() : 0;
            const SDL_Rect room{position.x + 2, position.y + 2, getSize().x - 4, getSize().y - 4 - captionRoom};
            SDL_Rect source = calcDrawingRect(picture, 0, 0);
            if(source.w > 0 && source.h > 0) {
                const double scale = std::min(double(room.w) / source.w, double(room.h) / source.h);
                SDL_Rect dest{0, 0, int(source.w * scale), int(source.h * scale)};
                dest.x = room.x + (room.w - dest.w) / 2;
                dest.y = room.y + (room.h - dest.h) / 2;
                SDL_RenderCopy(renderer, picture, nullptr, &dest);
            }
            if(layout == Layout::PictureOverlay) {
                drawPlate(overlayTexture, caption, fontSize, position.x + getSize().x / 2,
                          position.y + getSize().y - 2, 0, getSize().x - 4);
            }
            if(!badge.empty()) drawPlate(badgeTexture, badge, 11, position.x + getSize().x - 2, position.y + 2, 1, 0);
        }
        if(progress >= 0.0f) {
            // Above the icon and the caption, never across them.
            const int room = getSize().x - 2;
            SDL_Rect track{position.x + 1, position.y + 1, room, 3};
            SDL_Rect done{track.x, track.y, int(room * std::min(progress, 1.0f)), track.h};
            renderFillRect(renderer, &track, COLOR_RGB(24, 16, 12));
            if(done.w > 0) renderFillRect(renderer, &done, COLOR_RGB(255, 211, 116));
        }
        if(!isEnabled()) {
            SDL_Rect face{position.x, position.y, getSize().x, getSize().y};
            renderFillRect(renderer, &face, COLOR_RGBA(0, 0, 0, 120));
        }
    }

protected:
    void invalidateTextures() override {
        Button::invalidateTextures();
        badgeTexture.reset();
        overlayTexture.reset();
    }

    void updateTextures() override {
        Button::updateTextures();
        if(pUnpressedTexture) return;
        setSurfaces(createFace(false, false), createFace(true, true), createFace(false, true));
    }

private:
    template<class Value>
    void change(Value& member, const Value& value) {
        if(member == value) return;
        member = value;
        invalidateTextures();
    }

    bool showsPicture() const {
        return layout == Layout::PictureAbove || layout == Layout::PictureOverlay || layout == Layout::PictureOnly;
    }
    int captionHeight() const { return pFontManager->getTextHeight(fontSize) - 1; }
    int iconSize(int height) const {
        return std::clamp(layout == Layout::IconAbove ? height - 4 - captionHeight() : height - 6, 10, 24);
    }

    /// Where a caption too wide for its button continues on a second line; 0 if it stays on one.
    std::size_t captionBreak(int space) const {
        if(captionWidth(caption, fontSize) <= space) return 0;
        for(std::size_t end = caption.find_last_of(" -"); end != std::string::npos && end > 0; end = caption.find_last_of(" -", end - 1))
            if(captionWidth(caption.substr(0, end + 1), fontSize) <= space) return end + 1;
        return 0;
    }

    std::string fittedCaption(int space) const { return fitted(caption, space); }

    /// The text shortened with ".." when even the smallest size is too wide.
    std::string fitted(std::string text, int space) const {
        if(captionWidth(text, fontSize) <= space) return text;
        while(!text.empty() && captionWidth(text + "..", fontSize) > space) {
            // Whole UTF-8 characters only.
            while(!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80) text.pop_back();
            if(!text.empty()) text.pop_back();
        }
        return text + "..";
    }

    sdl2::surface_ptr createFace(bool pressed, bool active) const {
        const int width = getSize().x, height = getSize().y;
        auto face = GUIStyle::getInstance().createButtonSurface(width, height, "", pressed, active);
        if(!face) return face;
        const auto palette = buttonPalette(settings.video.menuPalette, settings.video.uiSkin, pressed);
        Uint32 ink = MenuTheme::isCinematic() && active && !pressed ? MenuTheme::background : palette.foreground;
        Uint32 shadow = palette.shadow;
        if(danger) {
            SDL_FillRect(face.get(), nullptr, pressed ? COLOR_RGB(92, 34, 42) : COLOR_RGB(132, 46, 56));
            drawRect(face.get(), 0, 0, width - 1, height - 1, active ? COLOR_RGB(255, 211, 116) : COLOR_RGB(205, 119, 116));
            ink = COLOR_RGB(255, 244, 232);
            shadow = COLOR_TRANSPARENT;
        }
        const int shift = pressed ? 1 : 0;
        const auto stamp = [&](SDL_Surface* mark, int x, int y) {
            SDL_Rect dest{x + shift, y + shift, mark->w, mark->h};
            SDL_BlitSurface(mark, nullptr, face.get(), &dest);
        };
        const auto stampIcon = [&](int x, int y, int size) {
            if(icon == SidebarIcons::Icon::None) return;
            if(shadow != COLOR_TRANSPARENT)
                if(auto dark = SidebarIcons::create(icon, size, shadow)) stamp(dark.get(), x + 1, y + 1);
            if(auto mark = SidebarIcons::create(icon, size, ink)) stamp(mark.get(), x, y);
        };
        const auto stampText = [&](const std::string& text, int centerX, int centerY) {
            if(text.empty()) return;
            if(shadow != COLOR_TRANSPARENT)
                if(auto dark = pFontManager->createSurfaceWithText(text, shadow, fontSize))
                    stamp(dark.get(), centerX - dark->w / 2 + 1, centerY - dark->h / 2 + 1);
            if(auto mark = pFontManager->createSurfaceWithText(text, ink, fontSize))
                stamp(mark.get(), centerX - mark->w / 2, centerY - mark->h / 2);
        };
        const auto stampCaption = [&](int centerX, int centerY, int space) { stampText(fittedCaption(space), centerX, centerY); };
        const int size = iconSize(height);
        const int space = captionSpace(width);
        switch(layout) {
            case Layout::IconAbove:
                stampIcon((width - size) / 2, 3, size);
                stampCaption(width / 2, height - 1 - captionHeight() / 2, space);
                break;
            case Layout::IconBeside:
            case Layout::IconRow: {
                const int text = std::min(space, captionWidth(caption, fontSize));
                const int left = layout == Layout::IconRow ? 3 : (width - size - 4 - text) / 2;
                stampIcon(left, (height - size) / 2, size);
                stampCaption(left + size + 4 + text / 2, height / 2 + 1, space);   // the letters sit high in their line
                break;
            }
            case Layout::IconOnly:
                stampIcon((width - size) / 2, (height - size) / 2, size);
                break;
            case Layout::CaptionOnly:
                stampCaption(width / 2, height / 2, space);
                break;
            case Layout::PictureAbove:
                if(const std::size_t second = captionBreak(space)) {
                    stampText(fitted(caption.substr(0, second), space), width / 2, height - 1 - captionHeight() * 3 / 2);
                    stampText(fitted(caption.substr(second), space), width / 2, height - 1 - captionHeight() / 2);
                } else {
                    stampCaption(width / 2, height - 1 - captionHeight() / 2, space);
                }
                break;
            case Layout::PictureOverlay:
            case Layout::PictureOnly:
                break;
        }
        return face;
    }

    /// White text on a dark plate: centred above y (align 0) or with its top right corner at x, y (align 1).
    void drawPlate(sdl2::texture_ptr& texture, const std::string& text, int size, int x, int y, int align, int width) {
        if(!texture) texture = pFontManager->createTextureWithText(align ? text : fittedCaption(captionSpace(getSize().x)), COLOR_WHITE, size);
        if(!texture) return;
        const Point label = getTextureSize(texture.get());
        SDL_Rect plate{0, 0, align ? label.x + 4 : width, label.y - 2};
        plate.x = align ? x - plate.w : x - plate.w / 2;
        plate.y = align ? y : y - plate.h;
        renderFillRect(renderer, &plate, COLOR_RGBA(0, 0, 0, 170));
        const SDL_Rect dest{plate.x + (plate.w - label.x) / 2, plate.y - 1, label.x, label.y};
        SDL_RenderCopy(renderer, texture.get(), nullptr, &dest);
    }

    SidebarIcons::Icon icon = SidebarIcons::Icon::None;
    std::string caption;
    std::string badge;
    Layout layout = Layout::IconAbove;
    int fontSize = kFontSize;
    bool danger = false;
    float progress = -1.0f;
    SDL_Texture* picture = nullptr;
    sdl2::texture_ptr badgeTexture;
    sdl2::texture_ptr overlayTexture;
};

#endif
