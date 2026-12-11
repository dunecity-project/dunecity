#ifndef DUNE2REDITORPOLICY_H
#define DUNE2REDITORPOLICY_H

#include <FileClasses/GFXManager.h>
#include <misc/Dune2RClassicSprite.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <locale>
#include <sstream>
#include <string>

inline bool parseDune2RLocalScale(const std::string& text, float& scale) {
    std::istringstream input(text);
    input.imbue(std::locale::classic());
    float value = 0.0f;
    if(!(input >> value) || input.peek() != std::char_traits<char>::eof()
       || !std::isfinite(value) || value < 0.1f || value > 8.0f) return false;
    scale = value;
    return true;
}

inline std::string formatDune2RLocalScale(float scale) {
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output.precision(9);
    output << scale;
    return output.str();
}

struct Dune2REditorLayout {
    int width;
    int height;
    explicit Dune2REditorLayout(int screenWidth, int screenHeight)
        : width(std::min(620, screenWidth - 20)), height(std::min(560, screenHeight - 20)) {}

    SDL_Rect preview(bool imported) const {
        const int panelWidth = (width - 44) / 2;
        return {14 + (imported ? panelWidth + 16 : 0), 188, panelWidth, height - 330};
    }
};

#endif // DUNE2REDITORPOLICY_H
