#include <dunecity/RefineryPlacement.h>

// Read-only observations of ordinary all-AI games; no seat or controller orders.
namespace FirstRefineryProbe {
inline bool enabled() {
    static const bool value = std::getenv("BALANCE_FIRST_REFINERY_OBSERVER") != nullptr;
    return value;
}
inline void observe(Game& game) {
    static std::array<bool, NUM_HOUSES> refinerySeen{}, stallSeen{};
    if (!enabled()) return;
    const Uint32 cycle = game.getGameCycleCount();
    static const bool mcvAudit = std::getenv("BALANCE_FIRST_REFINERY_MCV_AUDIT") != nullptr;
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const House* house = game.getHouse(h);
        if (!house || house->getPlayerList().empty()) continue;
        if (cycle == 0 || cycle == MILLI2CYCLES(240000)) {
            Coord yard = Coord::Invalid(), mcv = Coord::Invalid();
            for (const auto* structure : structureList)
                if (structure->getOwner() == house && structure->getItemID() == Structure_ConstructionYard) {
                    yard = structure->getLocation();
                    break;
                }
            for (const auto* unit : unitList)
                if (unit->getOwner() == house && unit->getItemID() == Unit_MCV) {
                    mcv = unit->getLocation();
                    break;
                }
            int bridge = -1;
            for (const auto& player : house->getPlayerList())
                if (const auto* bot = dynamic_cast<const QuantBot*>(player.get())) {
                    bridge = int(bot->botConfig().force.firstRefineryBridge);
                    break;
                }
            SDL_Log("FIRST_REFINERY_OPENING: cycle=%u house=%d credits=%d yards=%d mcvs=%d yard_x=%d yard_y=%d mcv_x=%d mcv_y=%d bridge=%d tech=%d city_mode=%d",
                cycle, h, house->getCredits(), house->getNumItems(Structure_ConstructionYard),
                house->getNumItems(Unit_MCV), yard.x, yard.y, mcv.x, mcv.y, bridge,
                house->getTechLevel(), int(game.isCitySimEnabled()));
        }
        if (mcvAudit && cycle % MILLI2CYCLES(5000) == 0)
            for (const auto* unit : unitList)
                if (unit->getOwner() == house && unit->getItemID() == Unit_MCV) {
                    const auto* mcv = static_cast<const MCV*>(unit);
                    SDL_Log("FIRST_REFINERY_MCV: cycle=%u house=%d object=%u x=%d y=%d dest_x=%d dest_y=%d moving=%d forced=%d next_spot=%d health=%d can_deploy=%d",
                        cycle, h, unit->getObjectID(), unit->getLocation().x, unit->getLocation().y,
                        unit->getDestination().x, unit->getDestination().y, int(unit->isMoving()),
                        int(unit->wasForced()), int(unit->hasNextSpot()), unit->getHealth().lround(), int(mcv->canDeploy()));
                    const Coord target = unit->getDestination();
                    const Coord size = getStructureSize(Structure_ConstructionYard);
                    for (const auto* blocker : unitList) {
                        const Coord at = blocker->getLocation();
                        if (blocker == unit || blocker->getOwner() != house || !blocker->isAGroundUnit()
                            || at.x < target.x || at.x >= target.x + size.x
                            || at.y < target.y || at.y >= target.y + size.y) continue;
                        SDL_Log("FIRST_REFINERY_MCV_BLOCKER: cycle=%u house=%d mcv=%u object=%u item=%u x=%d y=%d dest_x=%d dest_y=%d moving=%d forced=%d mode=%d",
                            cycle, h, unit->getObjectID(), blocker->getObjectID(), blocker->getItemID(),
                            at.x, at.y, blocker->getDestination().x, blocker->getDestination().y,
                            int(blocker->isMoving()), int(blocker->wasForced()), int(blocker->getAttackMode()));
                    }
                }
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
                bool visible = true;
                for (int ty = std::max(0, y - 1); ty <= std::min(currentGameMap->getSizeY() - 1, y + size.y); ++ty)
                    for (int tx = std::max(0, x - 1); tx <= std::min(currentGameMap->getSizeX() - 1, x + size.x); ++tx) {
                        const auto* tile = currentGameMap->getTile(tx, ty);
                        visible = visible && tile->isExploredByTeam(house->getTeamID()) && !tile->isFoggedByTeam(house->getTeamID());
                    }
                SDL_Log("FIRST_REFINERY_SITE: cycle=%u house=%d x=%d y=%d in_range=%d sand_sides=%u access=%d reserved=%d safe=%d visible=%d",
                    cycle, h, x, y, int(inRange), sides, int(access), int(reserved), int(safe), int(visible));
            }
        SDL_Log("FIRST_REFINERY_CENSUS: cycle=%u house=%d credits=%d physical=%d in_range=%d in_range_shore=%d shore=%d safe_shore=%d",
            cycle, h, house->getCredits(), physical, reachable, reachableShore, shore, safeShore);
        if (bot->botConfig().force.firstRefineryBridge) {
            for (const auto* structure : structureList) {
                if (structure->getOwner() != house || structure->getItemID() != Structure_ConstructionYard) continue;
                const auto* yard = static_cast<const BuilderBase*>(structure);
                Coord refinery = Coord::Invalid();
                int steps = 0, cost = 0;
                const Coord slab = bot->firstRefineryBridgeSlab(yard, house->getCredits(), refinery, steps, cost);
                SDL_Log("FIRST_REFINERY_BRIDGE_AUDIT: cycle=%u house=%d mode=%d campaign=%d lost_refineries=%d workers=%d refinery_available=%d slab_available=%d slab_x=%d slab_y=%d refinery_x=%d refinery_y=%d steps=%d cost=%d",
                    cycle, h, int(bot->gameMode), int(bot->campaignPolicyApplies()), house->getNumLostItems(Structure_Refinery),
                    bot->getAIHarvesterCount(), int(bot->campaignAvailableToBuild(yard, Structure_Refinery)),
                    int(bot->campaignAvailableToBuild(yard, Structure_Slab1)), slab.x, slab.y, refinery.x, refinery.y, steps, cost);
                break;
            }
        }
    }
}
} // namespace FirstRefineryProbe
