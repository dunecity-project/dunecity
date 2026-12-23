#ifndef DUNECITY_SIDEBAR_ICONS_H
#define DUNECITY_SIDEBAR_ICONS_H

#include <Colors.h>
#include <misc/CursorAppearance.h>
#include <misc/SDL2pp.h>

#include <algorithm>
#include <cmath>

/// The pictures on the top bar and sidebar buttons, drawn as shapes on the 28-unit grid of
/// CursorAppearance so that an order has the same sign on its button and on its cursor.
namespace SidebarIcons {
enum class Icon {
    None,
    // Orders and tools that also have a cursor.
    Move, Attack, Patrol, Paths, Drop, Capture, Return, Deploy, Destruct, Heal, Repair, Bulldoze,
    // The whole game.
    Pause, Play, Options, Mentat, Stats, Budget, Feedback, ZoomOut, ZoomIn,
    // Tools, map views and building controls.
    RepairAndUpgrade, AiPartner, Skip, LandValue, Crime, Pollution, Sell, Upgrade, Bloom
};

inline float circle(SDL_FPoint p, float x, float y, float radius) {
    return std::hypot(p.x - x, p.y - y) - radius;
}
inline float ring(SDL_FPoint p, float x, float y, float radius, float halfWidth) {
    return std::abs(circle(p, x, y, radius)) - halfWidth;
}

/// A dollar sign around the grid's centre: two opposed three-quarter arcs and an upright.
inline float dollar(SDL_FPoint p) {
    const float upper = p.x > 14 && p.y > 10 ? 1000.0f : ring(p, 14, 10, 4, 1.4f);
    const float lower = p.x < 14 && p.y < 18 ? 1000.0f : ring(p, 14, 18, 4, 1.4f);
    return std::min({upper, lower, CursorAppearance::segmentDistance(p, {14, 3}, {14, 25}) - 0.9f});
}

/// Negative inside the shape. Only the sign matters.
inline float shape(Icon icon, SDL_FPoint p) {
    using namespace CursorAppearance;
    switch(icon) {
        case Icon::None:     return 1000;
        case Icon::Move:     return shapeDistance(Action::Move, p);
        case Icon::Attack:   return shapeDistance(Action::Attack, p);
        case Icon::Patrol:   return shapeDistance(Action::Patrol, p);
        case Icon::Paths:    return shapeDistance(Action::Paths, p);
        case Icon::Drop:     return shapeDistance(Action::Drop, p);
        case Icon::Capture:  return shapeDistance(Action::Capture, p);
        case Icon::Return:   return shapeDistance(Action::Return, p);
        case Icon::Deploy:   return shapeDistance(Action::Deploy, p);
        case Icon::Destruct: return shapeDistance(Action::Destruct, p);
        case Icon::Heal:     return shapeDistance(Action::Heal, p);
        case Icon::Repair:   return shapeDistance(Action::Repair, p);
        case Icon::Bulldoze: return shapeDistance(Action::Bulldoze, p);
        case Icon::Pause:
            return std::min(polygonDistance(p, {{6,4},{12,4},{12,24},{6,24}}),
                            polygonDistance(p, {{16,4},{22,4},{22,24},{16,24}}));
        case Icon::Play:
            return polygonDistance(p, {{7,3},{25,14},{7,25}});
        case Icon::Options: {
            const float radius = std::hypot(p.x - 14, p.y - 14);
            const float teeth = std::cos(8 * std::atan2(p.y - 14, p.x - 14)) > 0 ? 12.0f : 8.8f;
            return std::max(radius - teeth, 4.0f - radius);
        }
        case Icon::Mentat: {
            // Head and shoulders of the adviser.
            const float shoulders = std::hypot((p.x - 14) / 11, (p.y - 26) / 10) - 1;
            return std::min(circle(p, 14, 8, 5.5f), std::max(shoulders, p.y - 25));
        }
        case Icon::Stats:
            return std::min({polygonDistance(p, {{4,15},{9,15},{9,24},{4,24}}),
                             polygonDistance(p, {{11.5f,9},{16.5f,9},{16.5f,24},{11.5f,24}}),
                             polygonDistance(p, {{19,3},{24,3},{24,24},{19,24}})});
        case Icon::Budget:
            return std::min(ring(p, 14, 14, 11.5f, 1.2f), dollar({14 + (p.x - 14) * 1.45f, 14 + (p.y - 14) * 1.45f}));
        case Icon::Feedback:
            return std::max(std::min(polygonDistance(p, {{4,4},{24,4},{26,6},{26,17},{24,19},{4,19},{2,17},{2,6}}),
                                     polygonDistance(p, {{7,18},{15,18},{7,26}})),
                            -std::min({circle(p, 8.5f, 11.5f, 1.8f), circle(p, 14, 11.5f, 1.8f), circle(p, 19.5f, 11.5f, 1.8f)}));
        case Icon::ZoomOut:
        case Icon::ZoomIn: {
            const float glass = std::min({ring(p, 11.5f, 11.5f, 8.5f, 1.4f),
                                          segmentDistance(p, {18.5f,18.5f}, {24.5f,24.5f}) - 2.0f,
                                          segmentDistance(p, {8,11.5f}, {15,11.5f}) - 1.2f});
            return icon == Icon::ZoomOut ? glass : std::min(glass, segmentDistance(p, {11.5f,8}, {11.5f,15}) - 1.2f);
        }
        case Icon::RepairAndUpgrade:
            // The wrench moved to the left, an arrow up beside it.
            return std::min(shapeDistance(Action::Repair, {p.x * 1.25f + 1, p.y * 1.25f - 3}),
                            polygonDistance(p, {{21,2},{27,10},{23,10},{23,18},{19,18},{19,10},{15,10}}));
        case Icon::AiPartner:
            return std::min({std::max(polygonDistance(p, {{5,9},{23,9},{23,23},{5,23}}),
                                      -std::min({circle(p, 10, 14.5f, 2.1f), circle(p, 18, 14.5f, 2.1f),
                                                 segmentDistance(p, {10,19.5f}, {18,19.5f}) - 0.8f})),
                             segmentDistance(p, {14,4}, {14,9}) - 1.0f, circle(p, 14, 3.5f, 2),
                             segmentDistance(p, {2.5f,13}, {2.5f,19}) - 1.0f, segmentDistance(p, {25.5f,13}, {25.5f,19}) - 1.0f});
        case Icon::Skip:
            return std::min({polygonDistance(p, {{3,5},{12,14},{3,23}}), polygonDistance(p, {{12,5},{21,14},{12,23}}),
                             segmentDistance(p, {23.5f,6}, {23.5f,22}) - 1.5f});
        case Icon::LandValue:
            // A price tag.
            return std::max(polygonDistance(p, {{13,3},{25,3},{25,15},{14,26},{2,14}}), -circle(p, 20, 8, 2.2f));
        case Icon::Crime:
            // A burglar's mask.
            return std::max(std::hypot((p.x - 14) / 13, (p.y - 13) / 7.5f) - 1,
                            -std::min({circle(p, 8.5f, 13, 3), circle(p, 19.5f, 13, 3), circle(p, 14, 21.5f, 4)}));
        case Icon::Pollution:
            // A works with a smoking chimney.
            return std::min({polygonDistance(p, {{2,25},{2,16},{8,12},{8,16},{14,12},{14,16},{18,16},{19,9},{24,9},{25,25}}),
                             circle(p, 20, 5, 2.4f), circle(p, 15, 4, 2.0f), circle(p, 10.5f, 5, 1.5f)});
        case Icon::Sell:     return dollar(p);
        case Icon::Upgrade:
            return polygonDistance(p, {{14,3},{25,14},{18.5f,14},{18.5f,25},{9.5f,25},{9.5f,14},{3,14}});
        case Icon::Bloom:
            // Spice bursting from the sand.
            return std::min({std::max(circle(p, 14, 26, 9), p.y - 25), segmentDistance(p, {14,4}, {14,14}) - 1.4f,
                             segmentDistance(p, {5,8}, {9,16}) - 1.4f, segmentDistance(p, {23,8}, {19,16}) - 1.4f});
    }
    return 1000;
}

/// The icon as a square picture of the given size and colour, smooth at any size.
inline sdl2::surface_ptr create(Icon icon, int size, Uint32 color) {
    sdl2::surface_ptr surface{SDL_CreateRGBSurfaceWithFormat(0, size, size, 32, SDL_PIXELFORMAT_RGBA32)};
    if(!surface) return surface;
    constexpr int samples = 4;
    constexpr float extent = 30;    // the grid's 28 units and one unit of margin on each side
    const SDL_Color ink = RGBA2SDL(color);
    for(int y = 0; y < size; ++y) {
        auto* row = reinterpret_cast<Uint32*>(static_cast<Uint8*>(surface->pixels) + y * surface->pitch);
        for(int x = 0; x < size; ++x) {
            int coverage = 0;
            for(int sy = 0; sy < samples; ++sy) for(int sx = 0; sx < samples; ++sx)
                coverage += shape(icon, {(x + (sx + 0.5f) / samples) * extent / size - 1,
                                         (y + (sy + 0.5f) / samples) * extent / size - 1}) <= 0;
            row[x] = SDL_MapRGBA(surface->format, ink.r, ink.g, ink.b, static_cast<Uint8>(coverage * 255 / (samples * samples)));
        }
    }
    SDL_SetSurfaceBlendMode(surface.get(), SDL_BLENDMODE_BLEND);
    return surface;
}
}

#endif
