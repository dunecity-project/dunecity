#include <WeaponRangeOverlay.h>

#include <Game.h>
#include <House.h>
#include <Map.h>
#include <ObjectBase.h>
#include <ScreenBorder.h>
#include <globals.h>
#include <units/UnitBase.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace {

constexpr int kSegments = 64;       ///< a multiple of 8: the shape has a corner every 45 degrees
constexpr std::size_t kMaxShown = 64;

struct Reach {
    float x, y;         ///< centre, in world pixels
    float radius;       ///< in world pixels
    float diagonal;     ///< how much of the shorter side the distance measure counts
    bool enemy;
    bool aircraft;      ///< only against ornithopters

    float distanceTo(float px, float py) const {
        const float dx = std::abs(px - x), dy = std::abs(py - y);
        return std::max(dx, dy) + std::min(dx, dy) * diagonal;
    }
    SDL_FPoint at(int step) const {
        const float angle = 2 * static_cast<float>(M_PI) * step / kSegments;
        const float dx = std::cos(angle), dy = std::sin(angle);
        const float scale = radius / (std::max(std::abs(dx), std::abs(dy)) + std::min(std::abs(dx), std::abs(dy)) * diagonal);
        return {x + dx * scale, y + dy * scale};
    }
    bool sameOutline(const Reach& other) const { return enemy == other.enemy && aircraft == other.aircraft; }
};

SDL_Point toScreen(SDL_FPoint world) {
    return {screenborder->world2screenX(world.x), screenborder->world2screenY(world.y)};
}

/// Another house's object only while this player sees it: a ring must not betray where it went.
bool mayShow(const ObjectBase& object) {
    if(object.getOwner() == pLocalHouse || currentGame->isObserving() || currentGame->canControlHouse(object.getOwner())) return true;
    if(pLocalHouse == nullptr) return false;
    const int team = pLocalHouse->getTeamID();
    const Coord& location = object.getLocation();
    return object.isVisible(team) && currentGameMap->tileExists(location)
        && !currentGameMap->getTile(location)->isFoggedByTeam(team);
}

void collect(const ObjectBase& object, std::vector<Reach>& reaches) {
    const bool razor = currentGame->usesRazorUnitRules();
    // ObjectBase::getWeaponDistanceTo and DynastyProjectile::distance.
    constexpr float octile = 0.41421356f, dynasty = 0.5f;
    Reach reach;
    if(object.isAUnit()) {
        reach.x = object.getRealX().toFloat();
        reach.y = object.getRealY().toFloat();
    } else {
        const Coord centre = object.getCenterPoint();
        reach.x = static_cast<float>(centre.x);
        reach.y = static_cast<float>(centre.y);
    }
    reach.radius = static_cast<float>(object.getWeaponRange() * TILESIZE);
    reach.diagonal = razor ? dynasty : octile;
    reach.enemy = pLocalHouse != nullptr && !currentGame->isObserving()
        && object.getOwner()->getTeamID() != pLocalHouse->getTeamID();
    reach.aircraft = false;
    reaches.push_back(reach);

    // ObjectBase::targetInWeaponRange: a Rocket Turret meets ornithopters at three times its range,
    // as some units do under the Mega Drive hacks' rules.
    const int aircraftRange = object.getItemID() == Structure_RocketTurret ? 3 * object.getWeaponRange()
                                                                           : object.antiAircraftRange();
    if(aircraftRange > object.getWeaponRange()) {
        reach.radius = static_cast<float>(aircraftRange * TILESIZE);
        reach.diagonal = dynasty;
        reach.aircraft = true;
        reaches.push_back(reach);
    }
}

void fill(const Reach& reach, SDL_Color color) {
    std::array<SDL_Vertex, kSegments + 1> vertices{};
    std::array<int, kSegments * 3> indices{};
    const auto vertex = [&](SDL_FPoint world) {
        const SDL_Point p = toScreen(world);
        return SDL_Vertex{{static_cast<float>(p.x), static_cast<float>(p.y)}, color, {0, 0}};
    };
    vertices[kSegments] = vertex({reach.x, reach.y});
    for(int step = 0; step < kSegments; ++step) {
        vertices[step] = vertex(reach.at(step));
        indices[step * 3] = kSegments;
        indices[step * 3 + 1] = step;
        indices[step * 3 + 2] = (step + 1) % kSegments;
    }
    SDL_RenderGeometry(renderer, nullptr, vertices.data(), static_cast<int>(vertices.size()),
                       indices.data(), static_cast<int>(indices.size()));
}

void outline(const Reach& reach, const std::vector<Reach>& reaches, SDL_Color color) {
    const auto covered = [&](SDL_FPoint point) {
        return std::any_of(reaches.begin(), reaches.end(), [&](const Reach& other) {
            return &other != &reach && other.sameOutline(reach) && other.distanceTo(point.x, point.y) < other.radius - 1;
        });
    };
    SDL_FPoint previous = reach.at(0);
    bool previousCovered = covered(previous);
    for(int step = 1; step <= kSegments; ++step) {
        const SDL_FPoint next = reach.at(step);
        const bool nextCovered = covered(next);
        const bool dashGap = reach.aircraft && step % 2 == 0;
        if(!dashGap && !(previousCovered && nextCovered)) {
            SDL_FPoint from = previous, to = next;
            if(previousCovered != nextCovered) {
                // Two outlines meet inside this segment: draw it up to that point.
                SDL_FPoint free = previousCovered ? next : previous, hidden = previousCovered ? previous : next;
                for(int halving = 0; halving < 6; ++halving) {
                    const SDL_FPoint middle{(free.x + hidden.x) / 2, (free.y + hidden.y) / 2};
                    (covered(middle) ? hidden : free) = middle;
                }
                (previousCovered ? from : to) = free;
            }
            const SDL_Point a = toScreen(from), b = toScreen(to);
            SDL_SetRenderDrawColor(renderer, 0, 0, 0, 130);
            SDL_RenderDrawLine(renderer, a.x, a.y + 1, b.x, b.y + 1);
            SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, 210);
            SDL_RenderDrawLine(renderer, a.x, a.y, b.x, b.y);
        }
        previous = next;
        previousCovered = nextCovered;
    }
}

}

bool WeaponRangeOverlay::shows(const ObjectBase& object) {
    return object.canAttack() && object.getWeaponRange() > 0;
}

void WeaponRangeOverlay::draw(const std::set<Uint32>& selection) {
    std::vector<Reach> reaches;
    std::size_t shown = 0;
    for(const Uint32 id : selection) {
        const ObjectBase* object = currentGame->getObjectManager().getObject(id);
        if(object == nullptr || !object->isActive() || !shows(*object) || !mayShow(*object)) continue;
        collect(*object, reaches);
        if(++shown == kMaxShown) break;
    }
    if(reaches.empty()) return;

    SDL_Rect previousClip{};
    const bool clipped = SDL_RenderIsClipEnabled(renderer);
    SDL_RenderGetClipRect(renderer, &previousClip);
    SDL_Rect field = screenborder->getDrawingRect();
    if(clipped) SDL_IntersectRect(&field, &previousClip, &field);
    SDL_RenderSetClipRect(renderer, &field);
    Uint8 r, g, b, a;
    SDL_GetRenderDrawColor(renderer, &r, &g, &b, &a);
    SDL_BlendMode blend;
    SDL_GetRenderDrawBlendMode(renderer, &blend);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    for(const Reach& reach : reaches) {
        const SDL_Color color = reach.enemy ? SDL_Color{255, 90, 80, 24} : SDL_Color{255, 236, 150, 24};
        // Overlapping tints would add up to a blot, so only a lone selection is tinted.
        if(shown == 1 && !reach.aircraft) fill(reach, color);
        outline(reach, reaches, color);
    }

    SDL_SetRenderDrawBlendMode(renderer, blend);
    SDL_SetRenderDrawColor(renderer, r, g, b, a);
    SDL_RenderSetClipRect(renderer, clipped ? &previousClip : nullptr);
}
