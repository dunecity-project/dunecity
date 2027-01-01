#ifndef TEXTFIT_H
#define TEXTFIT_H

#include <FileClasses/FontManager.h>
#include <globals.h>
#include <misc/string_util.h>

#include <string>

/// The text, or as much of it as fits in `width` pixels with dots after it.
inline std::string fitText(const std::string& text, int width, int fontSize = 14) {
    if(pFontManager->getTextWidth(text, fontSize) <= width) return text;
    for(size_t length = utf8Length(text); length > 1; --length) {
        const std::string cut = utf8Substr(text, 0, length - 1) + "...";
        if(pFontManager->getTextWidth(cut, fontSize) <= width) return cut;
    }
    return text;
}

#endif // TEXTFIT_H
