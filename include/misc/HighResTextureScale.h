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
#include <array>
#include <cstdint>

namespace HighResTextureScale {

/// 144 px/tile = 9 * 16 px/tile (3x zoom-2 native = 9x Classic linear resolution).
inline constexpr int kOversampledClassicDensity = 9;
/// 96 px/tile = 6 * 16 px/tile (3x HD upscaled Sega Mega Drive resolution; 1:1 physical Retina pixels at zoom 2).
inline constexpr int kSegaHighResDensity = 6;
/// 32 px/tile = 2 * 16 px/tile (native Sega Mega Drive resolution).
inline constexpr int kSegaNativeDensity = 2;

struct FlatRegistry {
    static constexpr std::size_t kCapacity = 2048;
    static constexpr std::size_t kMask = kCapacity - 1;
    struct Entry {
        const SDL_Texture* key = nullptr;
        int density = 0;
    };

    std::array<Entry, kCapacity> slots{};
    std::size_t count = 0;

    static std::size_t hashPtr(const SDL_Texture* p) noexcept {
        std::uintptr_t v = reinterpret_cast<std::uintptr_t>(p);
        v ^= v >> 16;
        v *= static_cast<std::uintptr_t>(0x45d9f3bu);
        v ^= v >> 16;
        return static_cast<std::size_t>(v) & kMask;
    }

    void insert(const SDL_Texture* tex, int density) noexcept {
        if(!tex || density <= 0) return;
        std::size_t idx = hashPtr(tex);
        for(std::size_t probe = 0; probe < kCapacity; ++probe) {
            Entry& e = slots[(idx + probe) & kMask];
            if(e.key == tex) {
                e.density = density;
                return;
            }
            if(e.key == nullptr) {
                e.key = tex;
                e.density = density;
                ++count;
                return;
            }
        }
    }

    void erase(const SDL_Texture* tex) noexcept {
        if(!tex || count == 0) return;
        std::size_t idx = hashPtr(tex);
        for(std::size_t probe = 0; probe < kCapacity; ++probe) {
            std::size_t pos = (idx + probe) & kMask;
            if(slots[pos].key == nullptr) return;
            if(slots[pos].key == tex) {
                // Backward-shift deletion preserves probe chains without tombstones.
                --count;
                std::size_t hole = pos;
                for(std::size_t next = (hole + 1) & kMask; slots[next].key != nullptr; next = (next + 1) & kMask) {
                    const std::size_t ideal = hashPtr(slots[next].key);
                    const bool wraps = (hole < next) ? (ideal <= hole || ideal > next)
                                                     : (ideal <= hole && ideal > next);
                    if(wraps) {
                        slots[hole] = slots[next];
                        hole = next;
                    }
                }
                slots[hole] = Entry{};
                return;
            }
        }
    }

    int find(const SDL_Texture* tex) const noexcept {
        if(!tex || count == 0) return 0;
        std::size_t idx = hashPtr(tex);
        for(std::size_t probe = 0; probe < kCapacity; ++probe) {
            const Entry& e = slots[(idx + probe) & kMask];
            if(e.key == tex) return e.density;
            if(e.key == nullptr) return 0;
        }
        return 0;
    }

    void clear() noexcept {
        slots.fill(Entry{});
        count = 0;
    }
};

inline FlatRegistry& registry() noexcept {
    static FlatRegistry reg;
    return reg;
}

inline void registerTexture(const SDL_Texture* texture, int densityPerClassicTile) noexcept {
    registry().insert(texture, densityPerClassicTile);
}

inline void unregisterTexture(const SDL_Texture* texture) noexcept {
    registry().erase(texture);
}

inline void clear() noexcept {
    registry().clear();
}

/// Returns the registered oversampling density (e.g. 9 for 144 px/tile), or 0 for normal textures.
inline int densityOf(const SDL_Texture* texture) noexcept {
    return registry().find(texture);
}

/// Converts an oversampled texture cell dimension to logical pixels at the given zoomLevel (0..2).
inline int logicalSizeFor(const SDL_Texture* texture, int texCellSize, int zoomLevel) noexcept {
    const int density = densityOf(texture);
    if(density <= 0) return texCellSize;
    const int scale = zoomLevel + 1; // 1 (16px/tile), 2 (32px/tile), 3 (48px/tile)
    return (texCellSize * scale + density / 2) / density;
}

} // namespace HighResTextureScale

#endif // DUNECITY_HIGHRES_TEXTURE_SCALE_H
