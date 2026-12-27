/*
 *  This file is part of Dune Legacy / DuneCity.
 *
 *  Presentation-only oversampled texture density registry for High Res mode.
 *  Allows 144 px/tile (9x Classic) textures to be rendered directly into Retina
 *  backing buffers while keeping logical layout and hitboxes identical to Classic.
 */

#ifndef DUNECITY_HIGHRES_TEXTURE_SCALE_H
#define DUNECITY_HIGHRES_TEXTURE_SCALE_H

#include <SDL.h>
#include <unordered_map>

namespace HighResTextureScale {

/// 144 px/tile = 9 * 16 px/tile (3x zoom-2 native = 9x Classic linear resolution).
inline constexpr int kOversampledClassicDensity = 9;

inline std::unordered_map<const SDL_Texture*, int>& registry() {
    static std::unordered_map<const SDL_Texture*, int> map;
    return map;
}

inline void registerTexture(const SDL_Texture* texture, int densityPerClassicTile) {
    if(texture != nullptr && densityPerClassicTile > 0) {
        registry()[texture] = densityPerClassicTile;
    }
}

inline void unregisterTexture(const SDL_Texture* texture) {
    if(texture != nullptr) {
        registry().erase(texture);
    }
}

inline void clear() {
    registry().clear();
}

/// Returns the registered oversampling density (e.g. 9 for 144 px/tile), or 0 for normal textures.
inline int densityOf(const SDL_Texture* texture) {
    if(texture == nullptr) return 0;
    const auto& map = registry();
    if(map.empty()) return 0;
    const auto it = map.find(texture);
    return (it != map.end()) ? it->second : 0;
}

/// Converts an oversampled texture cell dimension to logical pixels at the given zoomLevel (0..2).
inline int logicalSizeFor(const SDL_Texture* texture, int texCellSize, int zoomLevel) {
    const int density = densityOf(texture);
    if(density <= 0) return texCellSize;
    const int scale = zoomLevel + 1; // 1 (16px/tile), 2 (32px/tile), 3 (48px/tile)
    return (texCellSize * scale + density / 2) / density;
}

} // namespace HighResTextureScale

#endif // DUNECITY_HIGHRES_TEXTURE_SCALE_H
