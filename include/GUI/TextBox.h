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

#ifndef TEXTBOX_H
#define TEXTBOX_H

#include "Widget.h"
#include <misc/draw_util.h>
#include <misc/string_util.h>
#include <misc/SDL2pp.h>
#include <misc/MobilePlatform.h>
#include <string>
#include <string_view>

#include <stdio.h>

/// A class for a text box
class TextBox : public Widget {
public:

    /// default constructor
    TextBox() : Widget() {
        fontSize = 14;
        textcolor = COLOR_DEFAULT;
        textshadowcolor = COLOR_DEFAULT;
        maxTextLength = -1;
        masked = false;
        pTextureWithoutCarret = nullptr;
        pTextureWithCarret = nullptr;
        lastCarretTime = SDL_GetTicks();
        enableResizing(true,false);
        resize(getMinimumSize().x,getMinimumSize().y);
    }

    /// destructor
    virtual ~TextBox() {
#ifdef DUNECITY_MOBILE
        if(isActive() && SDL_IsTextInputActive()) {
            SDL_StopTextInput();
        }
#endif
        invalidateTextures();
    }

    void setActive() override {
        const bool gainedFocus = !isActive();
        Widget::setActive();
        if(gainedFocus) {
            startPlatformTextInput();
        }
    }

    void setInactive() override {
        if(isActive()) {
            stopPlatformTextInput();
        }
        Widget::setInactive();
    }

    /**
        Returns true.
        \return true = activatable, false = not activatable
    */
    inline bool isActivatable() const override { return isEnabled(); };

    /**
        This method sets a new text for this text box.
        \param  Text The new text for this text box
    */
    virtual void setText(const std::string& text) {
        setText(text, false);
    }

    /**
        Get the text of this text box.
        \return the text of this text box
    */
    inline const std::string& getText() const { return text; };

    /**
        Sets a font size for this text box. Default font size of a text box is 14
        \param  fontSize      the size of the new font
    */
    virtual inline void setTextFontSize(int fontSize) {
        this->fontSize = fontSize;
        resize(getSize().x, getSize().y);
    }

    /**
        Gets the font size of this text box. Default font size of a text box is 14
        \return the font size of this text box
    */
    virtual inline int getTextFontSize() const {
       return fontSize;
    }

    /**
        Sets the text color for this text box.
        \param  textcolor       the color of the text (COLOR_DEFAULT = default color)
        \param  textshadowcolor the color of the shadow of the text (COLOR_DEFAULT = default color)
    */
    virtual inline void setTextColor(Uint32 textcolor, Uint32 textshadowcolor = COLOR_DEFAULT) {
        this->textcolor = textcolor;
        this->textshadowcolor = textshadowcolor;
        invalidateTextures();
    }

    /**
        Sets the maximum length of the typed text
        \param  maxTextLength   the maximum length, -1 = unlimited
    */
    virtual inline void setMaximumTextLength(int maxTextLength) {
        this->maxTextLength = maxTextLength;
    }

    /**
        Gets the maximum length of the typed text
    */
    virtual inline int getMaximumTextLength() const {
        return maxTextLength;
    }

    /**
        Sets the set of allowed characters for this text box.
        \param  allowedChars    the set of allowed chars or an empty string if everything is allowed
    */
    virtual inline void setAllowedChars(const std::string& allowedChars = "") {
        this->allowedChars = allowedChars;
    }

    /**
        Sets the set of forbidden characters for this text box.
        \param  forbiddenChars    the set of forbidden chars or an empty string if everything is allowed
    */
    virtual inline void setForbiddenChars(const std::string& forbiddenChars = "") {
        this->forbiddenChars = forbiddenChars;
    }

    /**
        Shows one '*' per character instead of the text, e.g. for an API key.
        \param  masked  true = mask the text, false = show it
    */
    virtual inline void setMasked(bool masked) {
        this->masked = masked;
        invalidateTextures();
    }

    /**
        Sets a faint text shown while the box is empty and not being typed in.
        \param  hint    what to type here
    */
    inline void setHint(const std::string& hint) {
        this->hint = hint;
        pHintTexture.reset();
    }

    /**
        Sets the function that should be called when the text of this text box changes.
        \param  pOnTextChange   A function to call on text change
    */
    inline void setOnTextChange(std::function<void (bool)> pOnTextChange) {
        this->pOnTextChange = pOnTextChange;
    }


    /**
        Sets the method that should be called when return is pressed
        \param  pOnReturn   A function to call on pressing return
    */
    inline void setOnReturn(std::function<void ()> pOnReturn) {
        this->pOnReturn = pOnReturn;
    }


    /**
        Returns the minimum size of this text box. The text box should not
        resized to a size smaller than this. If the text box is not resizeable
        in a direction this method returns the size in that direction.
        \return the minimum size of this text box
    */
    Point getMinimumSize() const override
    {
        return GUIStyle::getInstance().getMinimumTextBoxSize(fontSize);
    }

    /**
        This method resizes the text box. This method should only
        called if the new size is a valid size for this text box (See getMinumumSize).
        \param  newSize the new size of this progress bar
    */
    void resize(Point newSize) override
    {
        resize(newSize.x,newSize.y);
    }

    /**
        This method resizes the text box to width and height. This method should only be
        called if the new size is a valid size for this text box (See resizingXAllowed,
        resizingYAllowed, getMinumumSize).
        \param  width   the new width of this text box
        \param  height  the new height of this text box
    */
    void resize(Uint32 width, Uint32 height) override
    {
        Widget::resize(width,height);
        invalidateTextures();
    }

    /**
        This method updates all surfaces for this text box. This method will be called
        if this text box is resized or the text changes.
    */
    void updateTextures() override
    {
        if(pTextureWithoutCarret == nullptr || pTextureWithCarret == nullptr) {
            invalidateTextures();

            const std::string shownText = masked ? std::string(utf8Length(text), '*') : text;
            pTextureWithoutCarret = convertSurfaceToTexture(GUIStyle::getInstance().createTextBoxSurface(getSize().x, getSize().y, shownText, false, fontSize,  Alignment_Left, textcolor, textshadowcolor));
            pTextureWithCarret = convertSurfaceToTexture(GUIStyle::getInstance().createTextBoxSurface(getSize().x, getSize().y, shownText, true, fontSize, Alignment_Left, textcolor, textshadowcolor));
        }
    }

    /**
        Draws this text box to screen.
        \param  Position    Position to draw the text box to
    */
    void draw(Point position) override
    {
        if(isVisible() == false) {
            return;
        }

        updateTextures();

        if((pTextureWithoutCarret == nullptr) || (pTextureWithCarret == nullptr)) {
            return;
        }

        SDL_Rect dest = calcDrawingRect(pTextureWithoutCarret.get(), position.x, position.y);

        if(isActive()) {
            if((SDL_GetTicks() - lastCarretTime) < 500) {
                SDL_RenderCopy(renderer, pTextureWithCarret.get(), nullptr, &dest);
            } else {
                SDL_RenderCopy(renderer, pTextureWithoutCarret.get(), nullptr, &dest);
            }

            if(SDL_GetTicks() - lastCarretTime >= 1000) {
                lastCarretTime = SDL_GetTicks();
            }
        } else {
            SDL_RenderCopy(renderer, pTextureWithoutCarret.get(), nullptr, &dest);
            if(text.empty() && !hint.empty()) {
                if(pHintTexture == nullptr) {
                    pHintTexture = convertSurfaceToTexture(GUIStyle::getInstance().createLabelSurface(getSize().x - 8, getSize().y,
                        {hint}, fontSize, static_cast<Alignment_Enum>(Alignment_Left | Alignment_VCenter)));
                    if(pHintTexture == nullptr) return;
                    SDL_SetTextureAlphaMod(pHintTexture.get(), 120);
                }
                SDL_Rect hintRect = calcDrawingRect(pHintTexture.get(), position.x + 5, position.y);
                SDL_RenderCopy(renderer, pHintTexture.get(), nullptr, &hintRect);
            }
        }
    }

    /**
        Handles a left mouse click.
        \param  x x-coordinate (relative to the left top corner of the text box)
        \param  y y-coordinate (relative to the left top corner of the text box)
        \param  pressed true = mouse button pressed, false = mouse button released
        \return true = click was processed by the widget, false = click was not processed by the text box
    */
    bool handleMouseLeft(Sint32 x, Sint32 y, bool pressed) override
    {
        if((x < 0) || (x >= getSize().x) || (y < 0) || (y >= getSize().y)) {
            return false;
        }

        if((isEnabled() == false) || (isVisible() == false)) {
            return true;
        }

        if(pressed == true) {
            setActive();
            lastCarretTime = SDL_GetTicks();
        }
        return true;
    }

    /**
        Handles a key stroke.
        \param  key the key that was pressed or released.
        \return true = key stroke was processed by the text box, false = key stroke was not processed by the text box
    */
    bool handleKeyPress(SDL_KeyboardEvent& key) override
    {
        if((isVisible() == false) || (isEnabled() == false) || (isActive() == false)) {
            return true;
        }

        if(key.keysym.sym == SDLK_TAB) {
            setInactive();
            return true;
        }

        if(key.keysym.sym == SDLK_BACKSPACE) {
            if(text.size() != 0) {
                text = utf8Substr(text, 0, utf8Length(text)-1);
                if(pOnTextChange) {
                    pOnTextChange(true);
                }
            }
        } else if(key.keysym.sym == SDLK_RETURN) {
            if(pOnReturn) {
                pOnReturn();
            }
        } else if((key.keysym.sym == SDLK_v) && (key.keysym.mod & (KMOD_CTRL | KMOD_GUI))) {
            // Paste the clipboard as if it was typed
            char* clipboardText = SDL_GetClipboardText();
            if(clipboardText != nullptr) {
                insertText(clipboardText);
                SDL_free(clipboardText);
            }
        }

        invalidateTextures();

        return true;
    }


    /**
        Handles a text input event.
        \param  textInput the text input that was performed.
        \return true = text input was processed by the widget, false = text input was not processed by the widget
    */
    bool handleTextInput(SDL_TextInputEvent& textInput) override
    {
        if((isVisible() == false) || (isEnabled() == false) || (isActive() == false)) {
            return true;
        }

        insertText(textInput.text);

        return true;
    }

protected:
    void setActive(bool bActive) override {
        const bool focusChanged = (isActive() != bActive);
        if(focusChanged && !bActive) {
            stopPlatformTextInput();
        }

        Widget::setActive(bActive);

        if(focusChanged && bActive) {
            startPlatformTextInput();
        }
    }

    /**
        This method sets a new text for this text box.
        \param  text            The new text for this text box
        \param  bInteractive    Was this text change initiated by the user?
    */
    virtual void setText(const std::string& text, bool bInteractive) {
        bool bChanged = (text != this->text);
        this->text = text;
        invalidateTextures();
        if(bChanged && pOnTextChange) {
            pOnTextChange(bInteractive);
        }
    }

    /**
        This method frees all textures that are used by this text box
    */
    void invalidateTextures() override
    {
        pTextureWithoutCarret.reset();
        pTextureWithCarret.reset();
        pHintTexture.reset();
    }

private:
    sdl2::texture_ptr pHintTexture;
    std::string hint;
    static void startPlatformTextInput() {
#ifdef DUNECITY_MOBILE
        if(!SDL_IsTextInputActive()) {
            SDL_StartTextInput();
        }
#endif
    }

    static void stopPlatformTextInput() {
#ifdef DUNECITY_MOBILE
        if(SDL_IsTextInputActive()) {
            SDL_StopTextInput();
        }
#endif
    }

    /**
        Appends typed or pasted text within the maximum length and the allowed and forbidden
        characters. Control characters such as line breaks are dropped. Calls pOnTextChange once
        if the text changed.
        \param  newText the text to append
    */
    void insertText(const std::string& newText) {
        bool bChanged = false;
        size_t pos = 0;
        while(pos < newText.size()) {
            const unsigned char lead = static_cast<unsigned char>(newText[pos]);
            size_t seqLen = 1;
            if((lead & 0x80) == 0) {
                seqLen = 1;
            } else if((lead & 0xE0) == 0xC0) {
                seqLen = 2;
            } else if((lead & 0xF0) == 0xE0) {
                seqLen = 3;
            } else if((lead & 0xF8) == 0xF0) {
                seqLen = 4;
            } else {
                pos += 1;
                continue;
            }

            if(pos + seqLen > newText.size()) {
                break;
            }

            bool validCont = true;
            for(size_t i = 1; i < seqLen; ++i) {
                if((static_cast<unsigned char>(newText[pos + i]) & 0xC0) != 0x80) {
                    validCont = false;
                    break;
                }
            }
            if(!validCont) {
                pos += 1;
                continue;
            }

            const std::string_view codepoint(newText.data() + pos, seqLen);
            if(((seqLen > 1) || ((lead >= 32) && (lead != 127)))
                && ((maxTextLength < 0) || (static_cast<int>(utf8Length(text)) < maxTextLength))
                && (allowedChars.empty() || allowedChars.find(codepoint) != std::string::npos)
                && (forbiddenChars.find(codepoint) == std::string::npos)) {
                text.append(codepoint);
                bChanged = true;
            }

            pos += seqLen;
        }

        if(bChanged) {
            invalidateTextures();
            if(pOnTextChange) {
                pOnTextChange(true);
            }
        }
    }

    int fontSize;                               ///< the size of the font to use
    Uint32 textcolor;                           ///< Text color
    Uint32 textshadowcolor;                     ///< Text shadow color
    std::string text;                           ///< text in this text box
    int maxTextLength;                          ///< the maximum length of the typed text
    bool masked;                                ///< show one '*' per character instead of the text

    std::string allowedChars;                   ///< a set of allowed characters, empty string for everything allowed
    std::string forbiddenChars;                 ///< a set of forbidden characters, empty string for everything allowed

    Uint32 lastCarretTime;                      ///< Last time the carret changes from off to on or vise versa

    std::function<void (bool)> pOnTextChange;   ///< function that is called when the text of this text box changes
    std::function<void ()> pOnReturn;           ///< function that is called when return is pressed

    sdl2::texture_ptr pTextureWithoutCarret;         ///< Texture with carret off
    sdl2::texture_ptr pTextureWithCarret;            ///< Texture with carret on
};

#endif // TEXTBOX_H
