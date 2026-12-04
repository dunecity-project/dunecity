#include <dunecity/RefineryPlacement.h>

// Read-only observations of ordinary all-AI games; no seat or planner calls.
namespace FirstRefineryProbe {
inline bool enabled() {
    static const bool value = std::getenv("BALANCE_FIRST_REFINERY_OBSERVER") != nullptr;
    return value;
}
inline void observe(Game& game) {
    static std::array<bool, NUM_HOUSES> refinerySeen{}, stallSeen{};
    if (!enabled()) return;
    const Uint32 cycle = game.getGameCycleCount();
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        if (!house || house->getPlayerList().empty()) continue;
        if (!refinerySeen[h] && house->getNumItems(Structure_Refinery)) {
            refinerySeen[h] = true;
            for (const auto* structure : structureList) {
                if (structure->getOwner() != house || structure->getItemID() != Structure_Refinery) continue;
                SDL_Log("FIRST_REFINERY_COMPLETE: cycle=%u house=%d x=%d y=%d foundation_degrades=%d health=%d max_health=%d",
                    cycle, h, structure->getLocation().x, structure->getLocation().y,
                    int(structure->foundationDegrades), structure->getHealth().lround(), structure->getMaxHealth());
                break;
            }
        }
        if (cycle % MILLI2CYCLES(60000) == 0)
            SDL_Log("FIRST_REFINERY_INCOME: cycle=%u house=%d refineries=%d harvesters=%d income=%d credits=%d",
                cycle, h, house->getNumItems(Structure_Refinery), house->getNumItems(Unit_Harvester),
                house->getHarvestedSpice().lround(), house->getCredits());
        if (refinerySeen[h] || stallSeen[h] || house->getCredits() > 500) continue;
        stallSeen[h] = true;
        QuantBot* bot = nullptr;
        for (const auto& player : house->getPlayerList())
            if (auto* candidate = dynamic_cast<QuantBot*>(player.get())) { bot = candidate; break; }
        if (!bot) continue;
        const Coord size = getStructureSize(Structure_Refinery);
        int physical = 0, reachable = 0, reachableShore = 0, shore = 0, safeShore = 0;
        for (int y = 0; y <= currentGameMap->getSizeY() - size.y; ++y)
            for (int x = 0; x <= currentGameMap->getSizeX() - size.x; ++x) {
                if (!currentGameMap->okayToPlaceStructure(x, y, size.x, size.y, false, nullptr, false, Structure_Refinery)) continue;
                ++physical;
                const bool inRange = currentGameMap->okayToPlaceStructure(x, y, size.x, size.y, false, house, false, Structure_Refinery);
                const unsigned sides = RefineryPlacement::roadFreeSandSides(*currentGameMap, x, y, size.x, size.y);
                reachable += inRange;
                reachableShore += inRange && sides;
                shore += sides != 0;
                if (!sides) continue;
                const bool access = bot->preservesGroundAccess(Structure_Refinery, Coord(x, y));
                const bool reserved = bot->overlapsReservedStructure(x, y, size.x, size.y);
                const bool safe = bot->siteDangerAt(Coord(x, y), size, Structure_Refinery) == 0;
                safeShore += access && !reserved && safe;
                SDL_Log("FIRST_REFINERY_SITE: cycle=%u house=%d x=%d y=%d in_range=%d sand_sides=%u access=%d reserved=%d safe=%d",
                    cycle, h, x, y, int(inRange), sides, int(access), int(reserved), int(safe));
            }
        SDL_Log("FIRST_REFINERY_CENSUS: cycle=%u house=%d credits=%d physical=%d in_range=%d in_range_shore=%d shore=%d safe_shore=%d",
            cycle, h, house->getCredits(), physical, reachable, reachableShore, shore, safeShore);
    }
}
} // namespace FirstRefineryProbe
